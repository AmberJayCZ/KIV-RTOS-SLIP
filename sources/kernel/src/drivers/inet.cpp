#include <drivers/inet.h>
#include <fs/drivers/inet_fs.h>
#include <drivers/slip_diag.h>
#include <stdstring.h>

constexpr auto _TB_SIZE = 16;
char _addr_tb[_TB_SIZE];

// ======================= Internal functions 1 =========================

/**
 * \brief Swaps the byte order of a 16-bit value.
 * \param val Value in host or network byte order.
 * \return Value with swapped bytes.
 * \remark The swap must exchange the two bytes of the value, i.e. mask the low byte before shifting it into the high
 * position.
 */
uint16_t _rbo16(const uint16_t val) {
	return static_cast<uint16_t>(((val & 0x00FF) << 8) | ((val >> 8) & 0x00FF));
}

uint32_t _rbo32(const uint32_t val) {
	return ((val & 0x000000FF) << 24) | ((val & 0x0000FF00) << 8) | ((val & 0x00FF0000) >> 8) |
		   ((val & 0xFF000000) >> 24);
}

void _rbo_buffer(uint8_t* data, const uint32_t size) {
	if (!data || size < 2)
		return;

	uint32_t left = 0;
	uint32_t right = size - 1;

	while (left < right) {
		uint8_t temp = data[left];
		data[left] = data[right];
		data[right] = temp;

		left++;
		right--;
	}
}

// TODO: testing
uint16_t _calculate_1s_complement_sum(const uint16_t a, const uint16_t b) {
	uint16_t res = a + b;

	if (res < a) /* Bit overflow => add LSB */
		res++;

	return res;
}

// ======================= Interface functions =====================

TIP_Address_Container Get_Addr_Container(const NInternet_Protocol ip) {
	TIP_Address_Container c { 0, ip, false };
	memset(c.raw_addr, 0, MAX_ADDR_LEN);
	return c;
}

bool Compare_Addresses(const TIP_Address_Container& a, const TIP_Address_Container& b) {
	if (a._ip != b._ip)
		return false;

	switch (a._ip) {
		case NInternet_Protocol::V4: {
			auto ra = reinterpret_cast<const TIPv4_Address*>(&a.raw_addr);
			auto rb = reinterpret_cast<const TIPv4_Address*>(&b.raw_addr);
			return a.port == b.port && (*ra == *rb || (*ra == IPv4_Address_Any && *rb != IPv4_Address_None));
		}

		default:
			return false;
	}
}

TNetwork_Port HToN_Port(const TNetwork_Port port) {
	return _rbo16(port);
}

TNetwork_Port NToH_Port(const TNetwork_Port port) {
	return _rbo16(port);
}

void HToN_Addr(TIP_Address_Container& addr, const NInternet_Protocol ip) {
	if (addr._nbo)
		return;

	if (ip == NInternet_Protocol::V4) {
		TIPv4_Address& a = reinterpret_cast<uint32_t&>(addr.raw_addr);
		a = _rbo32(a);
	}
}

void NToH_Addr(TIP_Address_Container& addr, const NInternet_Protocol ip) {
	if (!addr._nbo)
		return;

	if (ip == NInternet_Protocol::V4) {
		TIPv4_Address& a = reinterpret_cast<uint32_t&>(addr.raw_addr);
		a = _rbo32(a);
	}
}

TIP_Address_Container AToN(const char* str, const NInternet_Protocol ip) {
	TIP_Address_Container addr = Get_Addr_Container(ip);

	if (!str)
		return addr;

	if (ip == NInternet_Protocol::V4) {
		unsigned char octets[4];
		int octet_index = 0;
		int current_val = -1;
		int digit_count = 0;
		bool valid = true;

		while (*str != '\0' && valid) {
			char c = *str;

			if (c >= '0' && c <= '9') {
				// Disallow leading zeros for individual octets (e.g., "192.168.01.1" is invalid)
				if (digit_count == 1 && current_val == 0) {
					valid = false;
				}

				if (current_val == -1) {
					current_val = 0;
				}

				current_val = current_val * 10 + (c - '0');

				// Octet value must be between 0 and 255
				if (current_val > 255) {
					valid = false;
				}

				digit_count++;
				// Maximum 3 digits per octet
				if (digit_count > 3) {
					valid = false;
				}
			}

			else if (c == '.') {
				// Must have at least one digit before a dot, and cannot exceed 3 dots
				if (digit_count == 0 || octet_index >= 3) {
					valid = false;
				}

				octets[octet_index++] = static_cast<unsigned char>(current_val);
				current_val = -1;
				digit_count = 0;
			}

			else {
				// Any character other than digits or dots is invalid
				valid = false;
			}

			str++;
		}

		// Must have exactly 4 octets (3 dots) and the final octet must terminate with digits
		if (!valid || octet_index != 3 || digit_count == 0) {
			// addr.raw_addr = reinterpret_cast<uint8_t*>(a);
			*reinterpret_cast<uint32_t*>(addr.raw_addr) = IPv4_Address_None;
			return addr;
		}

		octets[octet_index] = static_cast<unsigned char>(current_val);
		auto ap = reinterpret_cast<unsigned char*>(addr.raw_addr);

		for (auto i = 0; i <= 3; i++) {
			ap[i] = octets[i];
		}

		addr._nbo = true;
		return addr;
	}

	return addr;
}

char* NToA(const TIP_Address_Container& addr) {
	memset(_addr_tb, 0, _TB_SIZE);

	switch (addr._ip) {
		case NInternet_Protocol::V4: {
			auto idx = 0;

			for (auto i = 0; i < 3; i++) {
				itoa(addr.raw_addr[i], &_addr_tb[idx], 10);

				while (_addr_tb[idx] != '\0')
					idx++;

				_addr_tb[idx] = '.';
				idx++;
			}

			itoa(addr.raw_addr[3], &_addr_tb[idx], 10);

			return _addr_tb;
		}

		default:
			return _addr_tb;
	}
}

// ======================= Internal functions 2 ================================

uint32_t _get_header_length(const NInternet_Protocol ip) {
	if (ip == NInternet_Protocol::V4)
		return sizeof(TIPv4_Header);
	return 0;
}

uint32_t _get_header_length(const NTransport_Protocol tp) {
	if (tp == NTransport_Protocol::UDP)
		return sizeof(TUDP_Header);
	return 0;
}

uint32_t _get_address_length(const NInternet_Protocol ip) {
	if (ip == NInternet_Protocol::V4)
		return 4;
	return 0;
}

// Gets payload length from TP header
uint32_t _get_data_length(const char* h, const NTransport_Protocol tp) {
	if (tp == NTransport_Protocol::UDP)
		return NToH_Port(reinterpret_cast<const TUDP_Header*>(h)->Length) - sizeof(TUDP_Header);
	return 0;
}

// Selects address parsing function based on IP version
bool _parse_addr_str(const char* str, const NInternet_Protocol ip, TIP_Address_Container& addr) {
	switch (ip) {
		case NInternet_Protocol::V4: {
			addr = AToN(str, NInternet_Protocol::V4);
			return true;
		}

		default:
			return false;
	}
}

// Parses address from bytes in NBO
bool _parse_addr_bytes(const void* bytes, const NInternet_Protocol ip, TIP_Address_Container& addr) {
	switch (ip) {
		case NInternet_Protocol::V4: {
			auto r = reinterpret_cast<const uint8_t*>(bytes);

			for (auto i = 0; i < 4; i++) {
				addr.raw_addr[i] = r[i];
			}

			addr._ip = ip;
			addr._nbo = true;
			return true;
		}

		default:
			return false;
	}
}

// TODO: testing
// Zeroes buffer bytes for headers
uint32_t _create_headers(char* buff, const NInternet_Protocol ip, const NTransport_Protocol tp) {
	uint32_t written = 0;
	uint32_t size = 0;

	switch (ip) {
		case NInternet_Protocol::V4: {
			size = sizeof(TIPv4_Header);
			memset(buff, 0, size);
			written += size;
			break;
		}

		default:
			return 0;
	}

	switch (tp) {
		case NTransport_Protocol::UDP: {
			size = sizeof(TUDP_Header);
			memset(&buff[written], 0, size);
			written += size;
			break;
		}

		default:
			return 0;
	}

	return written;
}

// TODO: testing
// Fills headers
bool _fill_headers(char* buff, const NInternet_Protocol ip, const NTransport_Protocol tp,
				   const TIP_Address_Container& source, const TIP_Address_Container& destination,
				   const uint32_t message_length) {
	if (ip != NInternet_Protocol::V4 || tp != NTransport_Protocol::UDP)
		return false;

	// Build both headers byte by byte. The buffer has only byte alignment, so
	// casting it to packed/unpacked structs risks an unaligned access abort.
	constexpr uint32_t IP_HEADER_LEN = 20;
	constexpr uint32_t UDP_HEADER_LEN = 8;

	buff[0] = 0x45; // IHL = 5, version = 4
	buff[1] = 0x00; // DSCP = 0, ECN = 0
	const uint16_t total = HToN_Port(static_cast<uint16_t>(IP_HEADER_LEN + UDP_HEADER_LEN + message_length));
	buff[2] = static_cast<char>(total & 0xFF);
	buff[3] = static_cast<char>((total >> 8) & 0xFF);
	buff[4] = 0;
	buff[5] = 0; // Fragment ID
	buff[6] = 0;
	buff[7] = 0; // Flags / fragment offset
	buff[8] = static_cast<char>(Default_TTL);
	buff[9] = static_cast<char>(tp); // Encapsulated protocol
	buff[10] = 0;
	buff[11] = 0; // IP checksum (calculated later)

	for (uint32_t i = 0; i < 4; i++) {
		buff[12 + i] = static_cast<char>(source.raw_addr[i]);
		buff[16 + i] = static_cast<char>(destination.raw_addr[i]);
	}

	// Ports are stored in network byte order by the socket configuration.
	buff[20] = static_cast<char>(source.port & 0xFF);
	buff[21] = static_cast<char>((source.port >> 8) & 0xFF);
	buff[22] = static_cast<char>(destination.port & 0xFF);
	buff[23] = static_cast<char>((destination.port >> 8) & 0xFF);
	const uint16_t udp_len = HToN_Port(static_cast<uint16_t>(UDP_HEADER_LEN + message_length));
	buff[24] = static_cast<char>(udp_len & 0xFF);
	buff[25] = static_cast<char>((udp_len >> 8) & 0xFF);
	buff[26] = 0;
	buff[27] = 0; // UDP checksum (calculated later)

	return true;
}

// TODO: testing
// Calculates header checksums
bool _calculate_header_checksums(char* buff, const NInternet_Protocol ip, const NTransport_Protocol tp,
								 const TIP_Address_Container& source, const TIP_Address_Container& destination,
								 const char* message, const uint32_t message_length) {
	if (ip != NInternet_Protocol::V4 || tp != NTransport_Protocol::UDP)
		return false;

	constexpr uint32_t IP_HEADER_LEN = 20;
	constexpr uint32_t UDP_HEADER_LEN = 8;
	constexpr uint32_t UDP_OFFSET = IP_HEADER_LEN;

	// Read every word byte-wise - no reinterpret_cast into the packet buffer.
	auto read_word = [](const char* data, uint32_t index) -> uint16_t {
		return static_cast<uint16_t>(static_cast<uint8_t>(data[index])) |
			   (static_cast<uint16_t>(static_cast<uint8_t>(data[index + 1])) << 8);
	};

	uint16_t ip_sum = 0;
	for (uint32_t i = 0; i < IP_HEADER_LEN; i += 2)
		ip_sum = _calculate_1s_complement_sum(ip_sum, _rbo16(read_word(buff, i)));

	const uint16_t ip_checksum = static_cast<uint16_t>(~ip_sum & 0xFFFF);
	buff[10] = static_cast<char>((ip_checksum >> 8) & 0xFF);
	buff[11] = static_cast<char>(ip_checksum & 0xFF);

#if SLIP_UDP_CHECKSUMS_ENABLED
	// UDP pseudo header: protocol, length, source/destination addresses.
	uint16_t sum = _calculate_1s_complement_sum(0, static_cast<uint16_t>(tp));
	sum = _calculate_1s_complement_sum(sum, static_cast<uint16_t>(UDP_HEADER_LEN + message_length));

	const uint8_t* a = reinterpret_cast<const uint8_t*>(source.raw_addr);
	const uint8_t* b = reinterpret_cast<const uint8_t*>(destination.raw_addr);
	for (uint32_t i = 0; i < 4; i += 2) {
		const uint16_t wa = static_cast<uint16_t>(a[i]) | (static_cast<uint16_t>(a[i + 1]) << 8);
		const uint16_t wb = static_cast<uint16_t>(b[i]) | (static_cast<uint16_t>(b[i + 1]) << 8);
		sum = _calculate_1s_complement_sum(sum, _rbo16(wa));
		sum = _calculate_1s_complement_sum(sum, _rbo16(wb));
	}

	// UDP header and payload.
	for (uint32_t i = 0; i < UDP_HEADER_LEN; i += 2)
		sum = _calculate_1s_complement_sum(sum, _rbo16(read_word(buff, UDP_OFFSET + i)));

	uint32_t i = 0;
	for (; i + 1 < message_length; i += 2)
		sum = _calculate_1s_complement_sum(sum, _rbo16(read_word(message, i)));
	// A trailing odd byte forms the high half of the final 16-bit word.
	if (i < message_length)
		sum = _calculate_1s_complement_sum(sum, static_cast<uint16_t>(static_cast<uint8_t>(message[i]) << 8));

	uint16_t udp_checksum = static_cast<uint16_t>(~sum & 0xFFFF);
	if (udp_checksum == 0)
		udp_checksum = 0xFFFF;

	buff[UDP_OFFSET + 6] = static_cast<char>((udp_checksum >> 8) & 0xFF);
	buff[UDP_OFFSET + 7] = static_cast<char>(udp_checksum & 0xFF);
#else
	(void)source;
	(void)destination;
	(void)message;
	(void)message_length;
#endif

	return true;
}

// TODO: testing
// Creates headers, fills them and calculates checksums
uint32_t _make_headers(char* buff, const NInternet_Protocol ip, const NTransport_Protocol tp,
					   const TIP_Address_Container& source, const TIP_Address_Container& destination,
					   const char* message, const uint32_t message_length) {
	uint32_t written = _create_headers(buff, ip, tp);
	SLIP_STAGE(2);

	if (!_fill_headers(buff, ip, tp, source, destination, message_length))
		return 0;
	SLIP_STAGE(3);

	// IPv4 header checksum is mandatory; UDP checksum stays zero by default.
	if (!_calculate_header_checksums(buff, ip, tp, source, destination, message, message_length))
		return 0;
	SLIP_STAGE(4);

	return written;
}

/**
 * \brief Verifies the IPv4 header checksum.
 * \param headers Start of the IPv4 header.
 * \param ip Internet protocol version.
 * \param iph_length IPv4 header length in bytes.
 * \param tp Transport protocol carried by the packet.
 * \return True when the IPv4 header is valid and the transport protocol is supported.
 * \remark UDP checksum verification is intentionally omitted to keep the minimal stack independent of the transported
 * payload.
 */
bool _verify_header_checksums(const char* headers, const NInternet_Protocol ip, const uint32_t iph_length,
							  const NTransport_Protocol tp) {
	switch (ip) {
		case NInternet_Protocol::V4: {
			// Read every word byte-wise so an unaligned frame cannot trigger an
			// unaligned halfword load (the RX buffer is a plain char array).
			uint16_t sum = 0;

			for (uint32_t i = 0; i + 1 < iph_length; i += 2) {
				const uint16_t word = static_cast<uint16_t>(static_cast<uint8_t>(headers[i])) |
									  (static_cast<uint16_t>(static_cast<uint8_t>(headers[i + 1])) << 8);
				sum = _calculate_1s_complement_sum(sum, _rbo16(word));
			}

			if (sum != 0xFFFF) // Sum should be all 1s
				return false;

			break; // IP header sum is ok, continue to TP header
		}

		default:
			return false;
	}

	switch (tp) {
		case NTransport_Protocol::UDP: {
			// The UDP checksum is not verified, because the minimal stack validates only the IPv4 header checksum
			return true;
		}

		default:
			return false;
	}
}

// TODO: write
// Parses IP header
bool _parse_ip_header(const char* header_start, NInternet_Protocol& ip, NTransport_Protocol& tp,
					  TIP_Address_Container& src, TIP_Address_Container& dst, uint32_t& ihl, uint32_t& total_length) {
	const auto* bytes = reinterpret_cast<const uint8_t*>(header_start);
	ip = static_cast<NInternet_Protocol>((bytes[0] >> 4) & 0x0F);

	switch (ip) {
		case NInternet_Protocol::V4: {
			tp = static_cast<NTransport_Protocol>(bytes[9]);
			_parse_addr_bytes(&bytes[12], ip, src);
			_parse_addr_bytes(&bytes[16], ip, dst);
			ihl = static_cast<uint32_t>(bytes[0] & 0x0F) * 4;
			total_length = static_cast<uint32_t>((bytes[2] << 8) | bytes[3]);
			return true;
		}

		default:
			return false;
	}
}

/**
 * \brief Parses transport-layer ports and length.
 * \param header_start Start of the transport header.
 * \param tp Transport protocol identifier.
 * \param src Source endpoint updated with the source port.
 * \param dst Destination endpoint updated with the destination port.
 * \param thl Transport header length in bytes.
 * \param total_length Transport header and payload length in bytes.
 * \return True for a supported transport protocol.
 * \remark The previous UDP branch fell through to the failure branch, so no UDP packet could ever be accepted.
 */
bool _parse_tp_header(const char* header_start, const NTransport_Protocol tp, TIP_Address_Container& src,
					  TIP_Address_Container& dst, uint32_t& thl, uint32_t& total_length) {
	switch (tp) {
		case NTransport_Protocol::UDP: {
			const auto* bytes = reinterpret_cast<const uint8_t*>(header_start);
			src.port = static_cast<TNetwork_Port>((bytes[0] << 8) | bytes[1]);
			dst.port = static_cast<TNetwork_Port>((bytes[2] << 8) | bytes[3]);
			thl = sizeof(TUDP_Header);
			total_length = static_cast<uint32_t>((bytes[4] << 8) | bytes[5]);
			return true;
		}

		default:
			return false;
	}
}

// ======================= Internet Socket =====================================

CINet_Socket::CINet_Socket(NFile_Open_Mode mode)
	: IFile(NFile_Type_Major::Network_Socket), ip(NInternet_Protocol::V4), tp(NTransport_Protocol::UDP), mode(mode) {
	flags = 0;
}

bool CINet_Socket::Compare_Incoming_Source(const TIP_Address_Container& in_src) const {
	if (!(flags & static_cast<uint8_t>(NINet_Socket_Flags::CONNECTED)))
		return true; // If not connected then comparison ignored

	return Compare_Addresses(remote_addr, in_src);
}

bool CINet_Socket::Compare_Incoming_Destination(const TIP_Address_Container& in_dst) const {
	return Compare_Addresses(local_addr, in_dst);
}

NINet_Socket_Errors CINet_Socket::Configure(const NInternet_Protocol internet, const NTransport_Protocol transport) {
	if (flags & static_cast<uint8_t>(NINet_Socket_Flags::CONFIGURED))
		return NINet_Socket_Errors::REPEATED_CALL; // Overwriting configuration is not permitted

	ip = internet;
	tp = transport;
	flags |= static_cast<uint8_t>(NINet_Socket_Flags::CONFIGURED);
	return NINet_Socket_Errors::OK;
}

NINet_Socket_Errors CINet_Socket::Bind(const TIP_Address_Container& local) {
	if (!(flags & static_cast<uint8_t>(NINet_Socket_Flags::CONFIGURED)))
		return NINet_Socket_Errors::BIND_FAIL; // Cannot bind if socket not configured

	if (local._ip != ip || sINet_Socket_Provider.Get_Socket(local, tp))
		return NINet_Socket_Errors::REPEATED_CALL; // Overriding binding is not permitted

	local_addr = local;
	flags |= static_cast<uint8_t>(NINet_Socket_Flags::BOUND);
	return NINet_Socket_Errors::OK;
}

NINet_Socket_Errors CINet_Socket::Connect(const TIP_Address_Container& remote) {
	if (!(flags & static_cast<uint8_t>(NINet_Socket_Flags::BOUND)))
		return NINet_Socket_Errors::CONNECT_FAIL; // Cannot connect if socket not bound

	if (remote._ip != ip)
		return NINet_Socket_Errors::CONNECT_FAIL; // Need to bind to same address

	remote_addr = remote;
	flags |= static_cast<uint8_t>(NINet_Socket_Flags::CONNECTED);
	return NINet_Socket_Errors::OK;
}

uint32_t CINet_Socket::Send(const char* buff, const uint32_t num) {
	if (!(flags & static_cast<uint8_t>(NINet_Socket_Flags::CONNECTED)))
		return INET_SOCKET_ERROR;

	return Send_To(buff, num, remote_addr);
}

uint32_t CINet_Socket::Send_To(const char* buff, const uint32_t num, TIP_Address_Container& addr) {
	if (mode == NFile_Open_Mode::Read_Only)
		return INET_SOCKET_ERROR;

	return 0;
}

uint32_t CINet_Socket::Recv(char* buff, const uint32_t num) {
	if (!(flags & static_cast<uint8_t>(NINet_Socket_Flags::CONNECTED)))
		return INET_SOCKET_ERROR;

	return Recv_From(buff, num, remote_addr);
}

uint32_t CINet_Socket::Recv_From(char* buff, const uint32_t num, TIP_Address_Container& addr) {
	if (mode == NFile_Open_Mode::Write_Only)
		return INET_SOCKET_ERROR;

	return 0;
}

uint8_t CINet_Socket::Flags() const {
	return flags;
}

bool CINet_Socket::Compare_Local_Bind(const TIP_Address_Container& addr, const NTransport_Protocol tpv) const {
	return Compare_Addresses(local_addr, addr) && ip == addr._ip && tp == tpv;
}

uint32_t CINet_Socket::Read(char* buffer, uint32_t num) {
	return Recv(buffer, num);
}

uint32_t CINet_Socket::Write(const char* buffer, uint32_t num) {
	return Send(buffer, num);
}

bool CINet_Socket::Close() {
	flags |= static_cast<uint8_t>(NINet_Socket_Flags::CLOSED);
	sINet_Socket_Provider.Unregister_Socket(this);
	return true;
}

// ============================ Socket Provider ===================================

CINet_Socket_Provider::CINet_Socket_Provider() {
	for (auto i = 0; i < INET_MAX_REGISTERED_SOCKETS; i++) {
		bound[i] = nullptr;
	}

	// Kernel-internal lock - the userspace mutex API uses syscalls and is not usable here
	spinlock_init(&provider_mtx);
	sock_count = 0;
}

CINet_Socket_Provider::~CINet_Socket_Provider() {
	//
}

bool CINet_Socket_Provider::Register_Socket(CINet_Socket* socket) {
	spinlock_lock(&provider_mtx);

	if (sock_count == INET_MAX_REGISTERED_SOCKETS) {
		spinlock_unlock(&provider_mtx);
		return false;
	}

	bool registered = false;
	for (auto i = 0; i < INET_MAX_REGISTERED_SOCKETS; i++) {
		if (!bound[i]) {
			bound[i] = socket;
			registered = true;
			break;
		}
	}

	if (registered)
		sock_count++;

	spinlock_unlock(&provider_mtx);
	return registered;
}

bool CINet_Socket_Provider::Unregister_Socket(CINet_Socket* socket_addr) {
	spinlock_lock(&provider_mtx);

	for (auto i = 0; i < INET_MAX_REGISTERED_SOCKETS; i++) {
		if (bound[i] == socket_addr) {
			bound[i] = nullptr;
			sock_count--;
			spinlock_unlock(&provider_mtx);
			return true;
		}
	}

	spinlock_unlock(&provider_mtx);
	return false;
}

bool CINet_Socket_Provider::Contains(const CINet_Socket* socket) const {
	if (!socket)
		return false;

	for (const auto sock : bound) {
		if (sock == socket)
			return true;
	}

	return false;
}

CINet_Socket* CINet_Socket_Provider::Get_Socket(const TIP_Address_Container& address,
												const NTransport_Protocol tp) const {
	for (auto i = 0; i < INET_MAX_REGISTERED_SOCKETS; i++) {
		if (bound[i] && bound[i]->Compare_Local_Bind(address, tp))
			return bound[i];
	}

	return nullptr;
}

CINet_Socket_Provider sINet_Socket_Provider {};

// ============================= INet Filesystem ============================

bool Parse_IP(const char* str, uint32_t& end, NInternet_Protocol& ip) {
	if (!str)
		return false;

	constexpr int TMPS = 3;
	char tmp[TMPS];
	int eix = 0;
	end = 0;

	for (; str[end] != '/' && str[end] != '\0'; end++) {
		;
	}

	eix = static_cast<int>(end > TMPS) ? TMPS : end;
	strncpy(tmp, str, eix);
	tmp[eix - 1] = '\0';

	ip = static_cast<NInternet_Protocol>(atoi(tmp));
	return true;
}

bool Parse_TP(const char* str, uint32_t& end, NTransport_Protocol& tp) {
	if (!str)
		return false;

	constexpr int TMPS = 5;
	char tmp[TMPS];
	int eix = 0;
	end = 0;

	for (; str[end] != '/' && str[end] != '\0'; end++) {
		;
	}

	eix = static_cast<int>(end > TMPS) ? TMPS : end;
	strncpy(tmp, str, eix);
	tmp[eix - 1] = '\0';

	for (const auto& tpc : transport_protos) {
		if (strncmp(tmp, tpc.name, eix) == 0) {
			tp = tpc.proto;
			return true;
		}
	}

	return false;
}

bool Parse_Port(const char* str, uint32_t& end, TIP_Address_Container& c) {
	if (!str)
		return false;

	constexpr int TMPS = 6;
	char tmp[TMPS];
	int eix = 0;
	end = 0;

	for (; str[end] != '/' && str[end] != '\0'; end++) {
		;
	}

	eix = static_cast<int>(end > TMPS) ? TMPS : end;
	strncpy(tmp, str, eix);
	tmp[eix - 1] = '\0';

	c.port = static_cast<TNetwork_Port>(atoi(tmp));
	return true;
}

bool Parse_Addr(const char* str, uint32_t& end, TIP_Address_Container& c, const NInternet_Protocol ip) {
	if (!str)
		return false;

	constexpr int TMPS = 16;
	char tmp[TMPS];
	int eix = 0;
	end = 0;

	for (; str[end] != '/' && str[end] != '\0'; end++) {
		;
	}

	eix = static_cast<int>(end > TMPS) ? TMPS : end;
	strncpy(tmp, str, eix);
	tmp[eix - 1] = '\0';

	return _parse_addr_str(tmp, ip, c);
}