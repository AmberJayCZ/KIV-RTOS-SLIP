#pragma once

#include <fs/drivers/inet_fs.h>
#include <circbuffer.h>
#include <process/spinlock.h>
#include <drivers/slip_diag.h>

constexpr uint32_t SLIP_MAX_BOUND_SOCKETS = 10; // Limit of sockets that SLIP driver can bind
constexpr auto SLIP_DR_OUT_BUFF_SIZE = 1 << 14; // Size of SLIP driver output buffer
constexpr auto SLIP_SO_INP_BUFF_SIZE = 1 << 12; // Size of SLIP socket input buffer
constexpr auto SLIP_TB_SIZE = 1 << 10; // Size of SLIP transform buffer

/**
 * \brief Encodes characters into buffer according to SLIP encoding standard
 * \remark Encodes at most max(data_len, buffer_len - 1) characters
 * \param data bytes to encode
 * \param data_len length of data block
 * \param buffer encoding buffer
 * \param buffer_len size of the encoding buffer
 * \param end_position set to index in data where encoding was stopped
 * \param end_tag set to true if END was appended to message => encoding is complete
 * \return uint32_t amount of written bytes. If final end_position < data_len or end_tag is false
 * then encoding was not completed and needs to be continued from end_position
 */
uint32_t SLIP_Encode(const char* data, const uint32_t data_len, char* buffer, const uint32_t buffer_len,
					 uint32_t& end_position, bool& end_tag);

// SLIP socket class
class CSLIP_Socket : public CINet_Socket {
		private:
	char send_transform_buff[SLIP_TB_SIZE];
	NonBlocking_Circular_Buffer_Queue<char, SLIP_SO_INP_BUFF_SIZE> recv_buff;

		public:
	CSLIP_Socket(NFile_Open_Mode mode);

	~CSLIP_Socket() = default;

	NINet_Socket_Errors Bind(const TIP_Address_Container& local) override;

	/**
	 * \brief Sends one UDP datagram through the SLIP driver.
	 * \param buff UDP payload bytes.
	 * \param num Payload length.
	 * \param addr Destination endpoint.
	 * \return Number of payload bytes accepted, or INET_SOCKET_ERROR on failure.
	 * \remark The destination is taken from addr; Send() passes the configured remote endpoint.
	 * \remark Header encoding, payload encoding and queueing happen before the UART is pumped, so a small datagram is
	 * transmitted in one step.
	 */
	uint32_t Send_To(const char* buff, const uint32_t num, TIP_Address_Container& addr) override;

	/**
	 * \brief Receives one UDP payload from the socket queue.
	 * \param buff Destination buffer.
	 * \param num Destination buffer capacity.
	 * \param addr Remote endpoint updated with the datagram source.
	 * \return Payload length, 0 when empty, or INET_SOCKET_ERROR on invalid mode.
	 * \remark The driver queues complete IPv4 frames; this method consumes their headers and validates lengths and
	 * source addressing.
	 */
	uint32_t Recv_From(char* buff, const uint32_t num, TIP_Address_Container& addr) override;

	// Driver uses this to write into recv_buff
	uint32_t Buffer_Write(const char* buff, const uint32_t num);

	/**
	 * \brief Discards all bytes pending in the socket receive queue.
	 * \remark Called when a received frame is rejected, so the next receive starts on a frame boundary.
	 */
	void Discard_Queue();

	/**
	 * \brief Discards at most count bytes from the socket receive queue.
	 * \param count Number of bytes to remove.
	 * \remark Used to skip just the rest of a rejected frame while keeping any
	 * following frames intact.
	 */
	void Discard_Bytes(uint32_t count);

	/**
	 * @brief Closes socket and unregisters it from SLIP driver and socket provider
	 */
	bool Close() override;

	/**
	 * \brief Configures, binds and connects a plain DEV:slip socket.
	 * \param dir Requested IOCtl operation.
	 * \param ctlptr Pointer to a TSLIP_Socket_Config structure.
	 * \return True when all requested configuration steps succeeded.
	 * \remark This is the only way to configure a SLIP socket; DEV:slip itself carries no endpoint parameters.
	 */
	bool IOCtl(NIOCtl_Operation dir, void* ctlptr) override;
};

// SLIP driver class
class CSLIP_Driver : public IFilesystem_Driver {
		private:
	NonBlocking_Circular_Buffer_Queue<char, SLIP_DR_OUT_BUFF_SIZE> send_buff;
	spinlock_t driver_mtx;
	CSLIP_Socket* bound[SLIP_MAX_BOUND_SOCKETS];
	uint32_t sock_count;
	IFile* uart_file;

	char rx_frame[SLIP_TB_SIZE];
	uint32_t rx_frame_len;
	bool rx_escape;
	bool rx_ignore;

	/**
	 * \brief Parses and routes one complete SLIP frame.
	 * \param frame Decoded frame bytes.
	 * \param length Number of decoded bytes.
	 * \return True when the frame was delivered to a bound socket.
	 * \remark Only fixed-header IPv4/UDP frames are supported by this minimal network stack.
	 */
	bool Process_Frame(const char* frame, const uint32_t length);

		public:
	CSLIP_Driver();

	~CSLIP_Driver();

	// Registers socket in driver. Returns false if registration failed
	bool Register_Socket(CSLIP_Socket* socket);

	// Un-registers socket from driver. Returns false if socket was not found
	bool Unregister_Socket(CSLIP_Socket* socket_addr);

	// Gets socket by address and protocol. Returns nullptr if such socket was not found
	CSLIP_Socket* Get_Socket(const TIP_Address_Container& address, const NTransport_Protocol tpv) const;

	// Locks mutex
	void Lock_Buffer();

	// Writes size bytes from msg into output queue, requires exclusive access (i. e. prior Lock_Buffer() call and
	// subsequent Unlock_Buffer() call)
	uint32_t Send_Message(const char* msg, const uint32_t size);

	// Unlocks mutex
	void Unlock_Buffer();

	/**
	 * \brief Advances SLIP reception and transmission without blocking.
	 * \remark Called from socket syscalls so the network stack needs no dedicated kernel task.
	 */
	void Run_Driver_Step();

	void On_Register() override;

	/**
	 * \brief Opens a socket
	 * \remark Currently returns an unconfigured socket, path parsing was dropped due to issues
	 */
	IFile* Open_File(const char* path, NFile_Open_Mode mode) override;
};

// SLIP driver singleton
extern CSLIP_Driver fsSLIP_Driver;