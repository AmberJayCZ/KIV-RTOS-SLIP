#include <fs/drivers/slip_fs.h>
#include <fs/drivers/uart_fs.h>
#include <drivers/oled_ssd1306.h>

constexpr char END = 192;
constexpr char ESC = 219;
constexpr char ESC_END = 220;
constexpr char ESC_ESC = 221;

#if SLIP_DIAGNOSTICS_ENABLED
volatile uint32_t gSlipTxStage = 0;
volatile uint32_t gUartDiagCntl = 0;
volatile uint32_t gUartDiagLsr = 0;
volatile uint32_t gUartDiagBaud = 0;

// Tiny 3x5 hex font for on-screen register diagnostics.
static const uint8_t Hex_Font[16][5] = {
	{ 0b111, 0b101, 0b101, 0b101, 0b111 }, // 0
	{ 0b010, 0b110, 0b010, 0b010, 0b111 }, // 1
	{ 0b111, 0b001, 0b111, 0b100, 0b111 }, // 2
	{ 0b111, 0b001, 0b111, 0b001, 0b111 }, // 3
	{ 0b101, 0b101, 0b111, 0b001, 0b001 }, // 4
	{ 0b111, 0b100, 0b111, 0b001, 0b111 }, // 5
	{ 0b111, 0b100, 0b111, 0b101, 0b111 }, // 6
	{ 0b111, 0b001, 0b001, 0b001, 0b001 }, // 7
	{ 0b111, 0b101, 0b111, 0b101, 0b111 }, // 8
	{ 0b111, 0b101, 0b111, 0b001, 0b111 }, // 9
	{ 0b111, 0b101, 0b111, 0b101, 0b101 }, // A
	{ 0b110, 0b101, 0b110, 0b101, 0b110 }, // B
	{ 0b111, 0b100, 0b100, 0b100, 0b111 }, // C
	{ 0b110, 0b101, 0b101, 0b101, 0b110 }, // D
	{ 0b111, 0b100, 0b110, 0b100, 0b111 }, // E
	{ 0b111, 0b100, 0b110, 0b100, 0b100 }, // F
};

static void Draw_Hex(uint32_t row, uint32_t value, uint32_t digits) {
	for (uint32_t d = 0; d < digits; d++) {
		const uint32_t nibble = (value >> ((digits - 1 - d) * 4)) & 0xF;
		const uint32_t x0 = d * 4;
		for (uint32_t r = 0; r < 5; r++) {
			for (uint32_t c = 0; c < 3; c++) {
				if (Hex_Font[nibble][r] & (1 << (2 - c)))
					sDisplay_SSD1306.Set_Pixel(x0 + c, row * 8 + r, true);
			}
		}
	}
}

// Draw the current transmit stage as a row of bars plus the raw MiniUART
// register snapshot (CNTL, LSR, BAUD) so a live hang is fully diagnosable.
void Set_Slip_Stage(uint32_t stage) {
	gSlipTxStage = stage;
	Draw_Slip_Tx_Stage();
}

void Draw_Slip_Tx_Stage() {
#if SLIP_TX_STAGE_DEBUG_ENABLED
	if (!sDisplay_SSD1306.Is_Opened())
		return;

	// Only draw the bar row in the kernel; the userspace task redraws the text
	// lines. A full Clear()+Flip() here costs ~50 I2C transactions and would
	// stall the UART pump long enough to lose the host's reply.
	for (uint32_t x = 0; x < 120; x++) {
		for (uint32_t y = 0; y < 8; y++)
			sDisplay_SSD1306.Set_Pixel(x, y, false);
	}
	uint32_t stages = gSlipTxStage;
	if (stages > 11)
		stages = 11;
	for (uint32_t bar = 0; bar < stages; bar++) {
		for (uint32_t x = bar * 10; x < bar * 10 + 8; x++) {
			for (uint32_t y = 0; y < 8; y++)
				sDisplay_SSD1306.Set_Pixel(x, y, true);
		}
	}
	// Cap the worst TX poll count to 15 so it fits one row of bars.
	uint32_t poll_bars = gUartMaxTxPolls / 100000;
	if (poll_bars > 15)
		poll_bars = 15;
	// If TX timed out, encode LSR's low nibble in a third row.
	if (gUartMaxTxPolls >= 2000000) {
		for (uint32_t b = 0; b < (gUartLastLsr & 0xF); b++) {
			for (uint32_t x = b * 8; x < b * 8 + 6; x++) {
				for (uint32_t y = 16; y < 24; y++)
					sDisplay_SSD1306.Set_Pixel(x, y, true);
			}
		}
	}
	for (uint32_t b = 0; b < poll_bars; b++) {
		for (uint32_t x = b * 8; x < b * 8 + 6; x++) {
			for (uint32_t y = 8; y < 16; y++)
				sDisplay_SSD1306.Set_Pixel(x, y, true);
		}
	}
	sDisplay_SSD1306.Flip();
#endif // SLIP_TX_STAGE_DEBUG_ENABLED
}

// Draw the last transmit stage as a row of bars after a data abort.
void Draw_Slip_Abort_Stage() {
#if SLIP_TX_STAGE_DEBUG_ENABLED
	if (!sDisplay_SSD1306.Open(128, 32))
		return;

	sDisplay_SSD1306.Clear(false);
	uint32_t stages = gSlipTxStage;
	if (stages == 0) {
		for (uint32_t x = 112; x < 120; x++)
			for (uint32_t y = 0; y < 8; y++)
				sDisplay_SSD1306.Set_Pixel(x, y, true);
	}
	else {
		if (stages > 11)
			stages = 11;
		for (uint32_t bar = 0; bar < stages; bar++)
			for (uint32_t x = bar * 10; x < bar * 10 + 8; x++)
				for (uint32_t y = 0; y < 8; y++)
					sDisplay_SSD1306.Set_Pixel(x, y, true);
	}
	sDisplay_SSD1306.Flip();
#endif // SLIP_TX_STAGE_DEBUG_ENABLED
}
#endif // SLIP_DIAGNOSTICS_ENABLED

// ===================== SLIP functions =============================

uint32_t SLIP_Encode(const char* data, const uint32_t data_len, char* buffer, const uint32_t buffer_len,
					 uint32_t& end_position, bool& end_tag) {
	uint32_t written = 0;

	for (end_position = 0, end_tag = false; end_position < data_len && written < buffer_len - 1; end_position++) {
		if (data[end_position] == END) {
			buffer[written++] = ESC;
			buffer[written++] = ESC_END; /* writing is limited to buffer_len - 1 because of these doubled tags */
		}

		else if (data[end_position] == ESC) {
			buffer[written++] = ESC;
			buffer[written++] = ESC_ESC;
		}

		else {
			buffer[written++] = data[end_position];
		}
	}

	if (end_position == data_len && written < buffer_len) {
		buffer[written++] = END; /* Write END tag only if there is space left */
		end_tag = true;
	}

	return written;
}

// ===================== SLIP socket ================================

CSLIP_Socket::CSLIP_Socket(NFile_Open_Mode mode) : CINet_Socket(mode) {}

// ~CSLIP_Socket() override;

NINet_Socket_Errors CSLIP_Socket::Bind(const TIP_Address_Container& local) {
	if (fsSLIP_Driver.Get_Socket(local, tp))
		return NINet_Socket_Errors::BIND_FAIL;

	if (CINet_Socket::Bind(local) != NINet_Socket_Errors::OK)
		return NINet_Socket_Errors::BIND_FAIL;

	if (!fsSLIP_Driver.Register_Socket(this))
		return NINet_Socket_Errors::BIND_FAIL;

	return NINet_Socket_Errors::OK;
}

uint32_t CSLIP_Socket::Send(const char* buff, const uint32_t num) {
	if (!(flags & static_cast<uint8_t>(NINet_Socket_Flags::CONNECTED)))
		return INET_SOCKET_ERROR;

	return Send_To(buff, num, remote_addr);
}

/**
 * \brief Sends one UDP datagram through the SLIP driver.
 * \param buff UDP payload bytes.
 * \param num Payload length.
 * \param addr Destination endpoint.
 * \return Number of payload bytes accepted, or INET_SOCKET_ERROR on failure.
 * \remark The socket is connected, so the datagram always uses the configured remote endpoint.
 * \remark Header encoding, payload encoding and queueing happen before the UART is pumped, so a small datagram is
 * transmitted in one step.
 */
uint32_t CSLIP_Socket::Send_To(const char* buff, const uint32_t num, TIP_Address_Container& addr) {
	if (mode == NFile_Open_Mode::Read_Only)
		return INET_SOCKET_ERROR;

	SLIP_STAGE(1);
	const auto header_len = _make_headers(send_transform_buff, ip, tp, local_addr, remote_addr, buff, num);
	if (header_len == 0 || header_len >= SLIP_TB_SIZE)
		return INET_SOCKET_ERROR;

	uint32_t endpos = 0;
	bool finished = false;

	SLIP_STAGE(5);
	const auto header_enc = SLIP_Encode(send_transform_buff, header_len, &send_transform_buff[header_len],
										SLIP_TB_SIZE - header_len, endpos, finished);
	if (header_enc == 0)
		return INET_SOCKET_ERROR;
	// We assume that headers and their encoded copies can fit into a 1KiB buffer

	SLIP_STAGE(6);
	auto msg_enc = SLIP_Encode(buff, num, &send_transform_buff[header_len + header_enc - 1],
							   SLIP_TB_SIZE - (header_len + header_enc - 1), endpos, finished);
	// -1 because transform_buff[header_len + header_enc] is END tag from header encoding, which we overwrite
	uint32_t str_idx = endpos;

	// Get exclusive access to output queue
	SLIP_STAGE(7);
	fsSLIP_Driver.Lock_Buffer();

	SLIP_STAGE(8);
	const uint32_t first_len = msg_enc + header_enc - 1;
	// -1 because header_enc includes the END tag we overwrote
	if (fsSLIP_Driver.Send_Message(&send_transform_buff[header_len], first_len) != first_len) {
		fsSLIP_Driver.Unlock_Buffer();
		return INET_SOCKET_ERROR;
	}

	// If encoding was not completed, we encode and send the rest of the message.
	// Bound the retries so a stuck encoder cannot hard-hang the task.
	uint32_t encode_guard = 0;
	while (!finished && encode_guard++ < 16) {
		msg_enc = SLIP_Encode(&buff[str_idx], num - str_idx, send_transform_buff, SLIP_TB_SIZE, endpos, finished);
		str_idx += endpos;
		if (fsSLIP_Driver.Send_Message(send_transform_buff, msg_enc) != msg_enc) {
			fsSLIP_Driver.Unlock_Buffer();
			return INET_SOCKET_ERROR;
		}
	}

	// Release access to buffer
	SLIP_STAGE(9);
	fsSLIP_Driver.Unlock_Buffer();
	SLIP_STAGE(10);
	fsSLIP_Driver.Run_Driver_Step();
	SLIP_STAGE(11);

	// A truncated encoding means the frame was never terminated, so the peer
	// cannot decode it - report the failure instead of pretending success.
	return finished ? num : INET_SOCKET_ERROR;
}

uint32_t CSLIP_Socket::Recv(char* buff, const uint32_t num) {
	if (!(flags & static_cast<uint8_t>(NINet_Socket_Flags::CONNECTED)))
		return INET_SOCKET_ERROR;

	return Recv_From(buff, num, remote_addr);
}

/**
 * \brief Receives one IPv4/UDP datagram from the socket input queue.
 * \param buff Destination buffer for the UDP payload.
 * \param num Capacity of the destination buffer.
 * \param addr Remote endpoint; updated with the actual source on success.
 * \return Number of payload bytes copied, 0 when no datagram is available, or INET_SOCKET_ERROR on invalid mode.
 * \remark The SLIP driver stores one complete IPv4 frame per queue entry. The headers are consumed here so callers
 * receive only the UDP payload.
 */
uint32_t CSLIP_Socket::Recv_From(char* buff, const uint32_t num, TIP_Address_Container& addr) {
	if (mode == NFile_Open_Mode::Write_Only)
		return INET_SOCKET_ERROR;

	fsSLIP_Driver.Run_Driver_Step();

	if (recv_buff.Empty())
		return 0;

	char ip_header[sizeof(TIPv4_Header)];
	if (recv_buff.Multi_Remove(ip_header, sizeof(ip_header)) != sizeof(ip_header)) {
		Discard_Queue(); // Incomplete frame - discard the pending bytes
		return 0;
	}

	NInternet_Protocol in_ip = NInternet_Protocol::V4;
	NTransport_Protocol in_tp = NTransport_Protocol::UDP;
	auto in_src = Get_Addr_Container(in_ip);
	auto in_dst = Get_Addr_Container(in_ip);
	uint32_t iph_len = 0;
	uint32_t ip_total_len = 0;

	if (!_parse_ip_header(ip_header, in_ip, in_tp, in_src, in_dst, iph_len, ip_total_len)) {
		Discard_Queue(); // Malformed frame - discard the pending bytes
		return 0;
	}

	if (in_ip != NInternet_Protocol::V4 || in_tp != NTransport_Protocol::UDP || iph_len != sizeof(TIPv4_Header) ||
		ip_total_len < iph_len + sizeof(TUDP_Header)) {
		Discard_Queue(); // Rejected frame - discard the pending bytes
		return 0;
	}

	char tp_header[sizeof(TUDP_Header)];
	if (recv_buff.Multi_Remove(tp_header, sizeof(tp_header)) != sizeof(tp_header)) {
		Discard_Queue(); // Incomplete frame - discard the pending bytes
		return 0;
	}

	uint32_t tph_len = 0;
	uint32_t udp_total_len = 0;
	if (!_parse_tp_header(tp_header, in_tp, in_src, in_dst, tph_len, udp_total_len)) {
		Discard_Queue(); // Malformed frame - discard the pending bytes
		return 0;
	}

	if (tph_len != sizeof(TUDP_Header) || udp_total_len != ip_total_len - iph_len || udp_total_len < tph_len) {
		Discard_Queue(); // Rejected frame - discard the pending bytes
		return 0;
	}

	const auto payload_len = udp_total_len - tph_len;
	const auto headers_valid = _verify_header_checksums(ip_header, in_ip, iph_len, in_tp);
	// Compare_Incoming_Source already validates the connected remote endpoint.
	// The caller's addr is an output parameter filled in below.
	const auto src_match = Compare_Incoming_Source(in_src);
	char discard_buff[32];

	if (!headers_valid || !src_match) {
		for (uint32_t discarded = 0; discarded < payload_len;) {
			const auto chunk =
				(payload_len - discarded > sizeof(discard_buff)) ? sizeof(discard_buff) : payload_len - discarded;
			const auto removed = recv_buff.Multi_Remove(discard_buff, chunk);
			if (removed == 0)
				break;

			discarded += removed;
		}

		return 0;
	}

	addr = in_src;
	const auto copy_len = (payload_len < num) ? payload_len : num;
	if (recv_buff.Multi_Remove(buff, copy_len) != copy_len)
		return 0;

	for (uint32_t discarded = copy_len; discarded < payload_len;) {
		const auto chunk =
			(payload_len - discarded > sizeof(discard_buff)) ? sizeof(discard_buff) : payload_len - discarded;
		const auto removed = recv_buff.Multi_Remove(discard_buff, chunk);
		if (removed == 0)
			break;

		discarded += removed;
	}

	return copy_len;
}

/* Driver uses this to write into recv_buff */
uint32_t CSLIP_Socket::Buffer_Write(const char* buff, const uint32_t num) {
	if (num > recv_buff.Space())
		return 0; /* No data written if it would not fit */

	return recv_buff.Multi_Put(buff, num);
}

void CSLIP_Socket::Discard_Queue() {
	char discard_buff[32];
	uint32_t discarded = 0;

	while (true) {
		const auto removed = recv_buff.Multi_Remove(discard_buff, sizeof(discard_buff));
		if (removed == 0)
			break;

		discarded += removed;
	}
}

// IFile implementation - all methods for future reference

// uint32_t Read(char* buffer, uint32_t num) override;

// uint32_t Write(const char* buffer, uint32_t num) override;

bool CSLIP_Socket::Close() {
	CINet_Socket::Close();
	return fsSLIP_Driver.Unregister_Socket(this);
}

bool CSLIP_Socket::IOCtl(NIOCtl_Operation dir, void* ctlptr) {
	if (dir != NIOCtl_Operation::Set_Params || !ctlptr)
		return false;

	const auto* config = reinterpret_cast<const TSLIP_Socket_Config*>(ctlptr);
	if (config->ip != NInternet_Protocol::V4 || config->tp != NTransport_Protocol::UDP)
		return false;

	if (Configure(config->ip, config->tp) != NINet_Socket_Errors::OK)
		return false;

	if (config->has_local) {
		auto local = Get_Addr_Container(config->ip);
		for (auto i = 0; i < 4; i++)
			local.raw_addr[i] = config->local_ip[i];

		local.port = HToN_Port(config->local_port);
		local._nbo = true;

		if (Bind(local) != NINet_Socket_Errors::OK)
			return false;
	}

	if (config->has_remote) {
		auto remote = Get_Addr_Container(config->ip);
		for (auto i = 0; i < 4; i++)
			remote.raw_addr[i] = config->remote_ip[i];

		remote.port = HToN_Port(config->remote_port);
		remote._nbo = true;

		if (Connect(remote) != NINet_Socket_Errors::OK)
			return false;
	}

	return true;
}

// bool Wait(uint32_t count) override;

// bool Try_Wait_All_Reserve(uint32_t count) override;

// bool Wait_All_Acquire(uint32_t count) override;

// uint32_t Notify(uint32_t count) override;

// void Wait_Enqueue_Current() override;

// bool Wait_Dequeue_Process(uint32_t pid) override;

// ========================================= SLIP Driver ======================================

CSLIP_Driver::CSLIP_Driver() : sock_count(0), uart_file(nullptr), rx_frame_len(0), rx_escape(false), rx_ignore(false) {
	// Kernel-internal lock - the userspace mutex API uses syscalls and is not usable here
	spinlock_init(&driver_mtx);

	// Initialize bounding array
	for (auto i = 0; i < SLIP_MAX_BOUND_SOCKETS; i++) {
		bound[i] = nullptr;
	}
}

CSLIP_Driver::~CSLIP_Driver() {
	//
}

bool CSLIP_Driver::Register_Socket(CSLIP_Socket* socket) {
	if (sock_count == SLIP_MAX_BOUND_SOCKETS) /* Socket field is full */
		return false;

	spinlock_lock(&driver_mtx);

	for (auto i = 0; i < SLIP_MAX_BOUND_SOCKETS; i++) {
		if (!bound[i]) {
			bound[i] = socket;
			break;
		}
	}

	sock_count++;
	spinlock_unlock(&driver_mtx);
	return true;
}

bool CSLIP_Driver::Unregister_Socket(CSLIP_Socket* socket_addr) {
	spinlock_lock(&driver_mtx);

	for (auto i = 0; i < SLIP_MAX_BOUND_SOCKETS; i++) {
		if (bound[i] == socket_addr) {
			bound[i] = nullptr;
			sock_count--;
			spinlock_unlock(&driver_mtx);
			return true;
		}
	}

	spinlock_unlock(&driver_mtx);
	return false;
}

CSLIP_Socket* CSLIP_Driver::Get_Socket(const TIP_Address_Container& address, const NTransport_Protocol tpv) const {
	for (auto i = 0; i < SLIP_MAX_BOUND_SOCKETS; i++) {
		if (bound[i] && bound[i]->Compare_Local_Bind(address, tpv))
			return bound[i];
	}

	return nullptr;
}

void CSLIP_Driver::Lock_Buffer() {
	spinlock_lock(&driver_mtx);
}

uint32_t CSLIP_Driver::Send_Message(const char* msg, const uint32_t size) {
	// Put bytes one by one. Multi_Put() has a partial-count branch that can
	// spin when Count()/Empty() disagree, which dropped most frames.
	uint32_t sent = 0;
	for (; sent < size; sent++) {
		if (!send_buff.Put(msg[sent]))
			break;
	}

	return sent;
}

void CSLIP_Driver::Unlock_Buffer() {
	spinlock_unlock(&driver_mtx);
}

/**
 * \brief Parses and routes one complete SLIP frame.
 * \param frame Decoded frame bytes.
 * \param length Number of decoded bytes.
 * \return True when the frame was delivered to a bound socket.
 * \remark Only fixed-header IPv4/UDP frames are supported by this minimal network stack.
 */
bool CSLIP_Driver::Process_Frame(const char* frame, const uint32_t length) {
	if (length < sizeof(TIPv4_Header) + sizeof(TUDP_Header))
		return false;

	NInternet_Protocol ip = NInternet_Protocol::V4;
	NTransport_Protocol tp = NTransport_Protocol::UDP;
	auto src = Get_Addr_Container(ip);
	auto dst = Get_Addr_Container(ip);
	uint32_t iph_len = 0;
	uint32_t ip_total_len = 0;

	if (!_parse_ip_header(frame, ip, tp, src, dst, iph_len, ip_total_len))
		return false;

	if (ip != NInternet_Protocol::V4 || tp != NTransport_Protocol::UDP || iph_len != sizeof(TIPv4_Header) ||
		ip_total_len != length)
		return false;

	if (!_verify_header_checksums(frame, ip, iph_len, tp))
		return false;

	uint32_t tph_len = 0;
	uint32_t udp_total_len = 0;
	if (!_parse_tp_header(&frame[iph_len], tp, src, dst, tph_len, udp_total_len))
		return false;

	if (tph_len != sizeof(TUDP_Header) || udp_total_len != ip_total_len - iph_len || udp_total_len < tph_len)
		return false;

	bool delivered = false;

	// Register_Socket/Unregister_Socket mutate bound[] under driver_mtx, so the
	// lookup must hold the same lock to avoid handing the frame to a socket that
	// is being closed.
	spinlock_lock(&driver_mtx);
	for (auto* socket : bound) {
		if (socket && socket->Compare_Local_Bind(dst, tp)) {
			delivered = socket->Buffer_Write(frame, length) == length;
			break;
		}
	}
	spinlock_unlock(&driver_mtx);

	return delivered;
}

void CSLIP_Driver::Run_Driver_Step() {
	if (!uart_file)
		return;

	char uart_buff[64];
	uint32_t read = 0;

	SLIP_STAGE(10);

	while ((read = uart_file->Read(uart_buff, sizeof(uart_buff))) > 0) {
		for (uint32_t i = 0; i < read; i++) {
			uint8_t c = static_cast<uint8_t>(uart_buff[i]);

			if (c == static_cast<uint8_t>(END)) {
				if (rx_frame_len > 0 && !rx_ignore && !rx_escape)
					Process_Frame(rx_frame, rx_frame_len);

				rx_frame_len = 0;
				rx_escape = false;
				rx_ignore = false;
				continue;
			}

			if (rx_ignore)
				continue;

			if (rx_escape) {
				rx_escape = false;

				if (c == static_cast<uint8_t>(ESC_END))
					c = static_cast<uint8_t>(END);
				else if (c == static_cast<uint8_t>(ESC_ESC))
					c = static_cast<uint8_t>(ESC);
				else {
					rx_ignore = true;
					continue;
				}
			}
			else if (c == static_cast<uint8_t>(ESC)) {
				rx_escape = true;
				continue;
			}

			if (rx_frame_len < sizeof(rx_frame))
				rx_frame[rx_frame_len++] = static_cast<char>(c);
			else
				rx_ignore = true;
		}
	}

	// RX drained. Now the TX pump - split so a stall here is distinguishable.
	SLIP_STAGE(11);

	// Drain the queue one byte at a time. Multi_Remove() can spin in its
	// partial-count branch when Count()/Empty() disagree under concurrent
	// access, which is what stalled the TX pump for ~100 s.
	char byte = 0;
	uint32_t send_guard = 0;
	while (send_buff.Remove(&byte) && send_guard++ < SLIP_DR_OUT_BUFF_SIZE) {
		sUART0.Write(byte);
	}

	SLIP_STAGE(12);
}

void CSLIP_Driver::On_Register() {
	// Open UART file - requires free UART0
	uart_file = fsUART_FS_Driver.Open_File("0", NFile_Open_Mode::Read_Write);
	if (!uart_file)
		return;

	TUART_IOCtl_Params settings { NUART_Char_Length::Char_8, NUART_Baud_Rate::BR_115200,
								  NUART_Blocking_State::Non_Blocking };
	if (!uart_file->IOCtl(NIOCtl_Operation::Set_Params, &settings)) {
		uart_file->Close();
		uart_file = nullptr;
		return;
	}

#if SLIP_DIAGNOSTICS_ENABLED
	// Diagnostic: publish raw MiniUART registers as bars so a wrong AUX clock,
	// register base or baud divisor is visible on the OLED. Each nibble lights
	// that many pixels in one of three rows. CNTL should be 3, LSR bit 5 set,
	// BAUD should be 269 (0x10D) for 115200 from a 250 MHz core clock.
	gUartDiagCntl = sAUX.Get_Register(hal::AUX_Reg::MU_CNTL);
	gUartDiagLsr = sAUX.Get_Register(hal::AUX_Reg::MU_LSR);
	gUartDiagBaud = sAUX.Get_Register(hal::AUX_Reg::MU_BAUD);

	Draw_Slip_Tx_Stage();
#endif // SLIP_DIAGNOSTICS_ENABLED
}

IFile* CSLIP_Driver::Open_File(const char* path, NFile_Open_Mode mode) {
	uint32_t end = 0;
	NInternet_Protocol ipv = NInternet_Protocol::V4;
	NTransport_Protocol tpv = NTransport_Protocol::UDP;
	TIP_Address_Container local;
	TIP_Address_Container remote;
	bool parsed_protocols = false;
	bool parsed_locals = false;
	bool parsed_remotes = false;
	bool tmp = false;

	// Parse protocols
	if (path[end] != '\0') {
		tmp = Parse_IP(path, end, ipv);

		// If parsing failed or end was reached, signal error
		if (!tmp || !path[end])
			return nullptr;

		tmp = Parse_TP(&path[end + 1], end, tpv);

		if (!tmp)
			return nullptr;

		parsed_protocols = true;
	}

	// Parse local endpoint
	if (parsed_protocols && path[end] != '\0') {
		tmp = Parse_Addr(path, end, local, ipv);

		// If parsing failed or end was reached, signal error
		if (!tmp || !path[end])
			return nullptr;

		tmp = Parse_Port(&path[end + 1], end, local);

		if (!tmp)
			return nullptr;

		local.port = HToN_Port(local.port);
		parsed_locals = true;
	}

	// Parse remote endpoint
	if (parsed_locals && path[end] != '\0') {
		tmp = Parse_Addr(path, end, remote, ipv);

		// If parsing failed or end was reached, signal error
		if (!tmp || !path[end])
			return nullptr;

		tmp = Parse_Port(&path[end + 1], end, remote);

		if (!tmp)
			return nullptr;

		remote.port = HToN_Port(remote.port);
		parsed_remotes = true;
	}

	CSLIP_Socket* socket = new CSLIP_Socket(mode);
	tmp = true;

	if (parsed_protocols) {
		tmp = socket->Configure(ipv, tpv) == NINet_Socket_Errors::OK;
	}

	if (tmp && parsed_locals) {
		tmp = socket->Bind(local) == NINet_Socket_Errors::OK;
	}

	if (tmp && parsed_remotes) {
		tmp = socket->Connect(remote) == NINet_Socket_Errors::OK;
	}

	if (!tmp) {
		socket->Close();
		// maybe call free on pointer?
		return nullptr;
	}

	return socket;
}

CSLIP_Driver fsSLIP_Driver {};

CUART_FS_Driver fsUART_FS_Driver {};