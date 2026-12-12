#pragma once

#include <drivers/bridges/inet_defs.h>
#include <drivers/inet.h>
#include <fs/filesystem.h>
#include <process/spinlock.h>

// IFile calls on a TINet_Socket that return this value were erroneous
constexpr uint32_t INET_SOCKET_ERROR = 0xFFFFFFFF;
// Limit of sockets that can be registered in sINet_Socket_Provider
constexpr uint32_t INET_MAX_REGISTERED_SOCKETS = 10;

// Network socket status flags
enum class NINet_Socket_Flags : uint8_t {
	CLOSED = 1, // Socket is closed
	CONFIGURED = 2, // Socket is configured
	BOUND = 4, // Socket is bound to local interface
	CONNECTED = 8, // Socket is connected to remote host

	ERROR = 128, // Last operation caused an error
};

// Network socket error codes
enum class NINet_Socket_Errors : uint32_t {
	OK = 0, // No errors
	BIND_FAIL, // Binding to local interface failed
	CONNECT_FAIL, // Connecting to remote endpoint failed
	REPEATED_CALL // This method was already called once and cannot be called again
};

// Network socket class
class CINet_Socket : public IFile {
		protected:
	NInternet_Protocol ip; // Configured IP
	NTransport_Protocol tp; // Configured TP
	NFile_Open_Mode mode; // Configured file access mode
	TIP_Address_Container local_addr; // Bound local address
	TIP_Address_Container remote_addr; // Connected remote address
	uint8_t flags; // Active socket flags

	// Compares incoming source against remote address
	bool Compare_Incoming_Source(const TIP_Address_Container& in_src) const;

	// Compares incoming destination against local address
	bool Compare_Incoming_Destination(const TIP_Address_Container& in_dst) const;

		public:
	CINet_Socket(NFile_Open_Mode mode);

	~CINet_Socket() = default;

	// Sets the socket protocols. Socket configuration is permanent
	virtual NINet_Socket_Errors Configure(const NInternet_Protocol internet, const NTransport_Protocol transport);

	// Binds socket to local address. Binding is permanent
	virtual NINet_Socket_Errors Bind(const TIP_Address_Container& local);

	// Connects socket to remote address. Connecting is not permanent
	virtual NINet_Socket_Errors Connect(const TIP_Address_Container& remote);

	// Sends num bytes from buff. Requires connected socket, returns number of bytes sent or  INET_SOCKET_ERROR on fail
	virtual uint32_t Send(const char* buff, const uint32_t num);

	// Sends num bytes from buff to addr. Returns number of bytes sent or INET_SOCKET_ERROR on fail
	virtual uint32_t Send_To(const char* buff, const uint32_t num, TIP_Address_Container& addr);

	// Recieves at most num bytes into buff. Requires connected socket, returns number of bytes recieved or
	// INET_SOCKET_ERROR on fail
	virtual uint32_t Recv(char* buff, const uint32_t num);

	// Recieves at most num bytes from addr into buff. Returns number of bytes recieved or INET_SOCKET_ERROR on fail
	virtual uint32_t Recv_From(char* buff, const uint32_t num, TIP_Address_Container& addr);

	// Returns a bitmap of NINet_Socket_Flags that are set in this socket
	uint8_t Flags() const;

	// Tests if addr and tpv correspond to local bound address
	bool Compare_Local_Bind(const TIP_Address_Container& addr, const NTransport_Protocol tpv) const;

	/**
	 * \brief Reads from socket using IFile
	 *
	 * \param buffer input buffer
	 * \param num length of data
	 * \return uint32_t number of bytes read
	 */
	virtual uint32_t Read(char* buffer, uint32_t num) override;

	/**
	 * \brief Writes to socket using IFile
	 *
	 * \param buffer output buffer
	 * \param num length of data
	 * \return uint32_t number of bytes written
	 */
	virtual uint32_t Write(const char* buffer, uint32_t num) override;

	// Closes socket and un-registers it from control structs
	virtual bool Close() override;
};

class CINet_Socket_Provider {
		private:
	CINet_Socket* bound[INET_MAX_REGISTERED_SOCKETS];
	uint32_t sock_count;
	spinlock_t provider_mtx;

		public:
	CINet_Socket_Provider();

	~CINet_Socket_Provider();

	// Register socket in provider. Returns false if registration failed
	bool Register_Socket(CINet_Socket* socket);

	// Un-register socket_addr from provider. Returns false if socket_addr is not in provider
	bool Unregister_Socket(CINet_Socket* socket_addr);

	// Gets socket by address and tp. Returns nullptr if socket not found in bound socket array
	CINet_Socket* Get_Socket(const TIP_Address_Container& address, const NTransport_Protocol tp) const;
};

// Socket provider singleton
extern CINet_Socket_Provider sINet_Socket_Provider;