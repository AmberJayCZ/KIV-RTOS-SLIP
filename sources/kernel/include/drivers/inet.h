#pragma once

#include <drivers/bridges/inet_defs.h>

// Provides address container initialized with IP version
TIP_Address_Container Get_Addr_Container(const NInternet_Protocol ip);

// Converts port from host to network format
TNetwork_Port HToN_Port(const TNetwork_Port port);

/**
 * \brief Compares addresses, returns true if addresses and ports match
 * \remark IPv4 - also returns true if (a == ANY && b != NONE)
 */
bool Compare_Addresses(const TIP_Address_Container& a, const TIP_Address_Container& b);

/**
 * \brief Parses IP header and extracts data into reference parameters
 * \return false if parsing failed  (do not trust the data)
 */
bool _parse_ip_header(const char* header_start, NInternet_Protocol& ip, NTransport_Protocol& tp,
					  TIP_Address_Container& src, TIP_Address_Container& dst, uint32_t& ihl, uint32_t& total_length);

/**
 * \brief Parses transport-layer ports and length.
 * \return True for a supported transport protocol.
 */
bool _parse_tp_header(const char* header_start, const NTransport_Protocol tp, TIP_Address_Container& src,
					  TIP_Address_Container& dst, uint32_t& thl, uint32_t& total_length);

// The IPv4 header checksum is mandatory - Linux drops packets with a bad one,
// so it is always calculated. The UDP checksum is optional in IPv4 and stays
// zero unless SLIP_UDP_CHECKSUMS is defined.
#ifdef SLIP_UDP_CHECKSUMS
#define SLIP_UDP_CHECKSUMS_ENABLED 1
#else
#define SLIP_UDP_CHECKSUMS_ENABLED 0
#endif

/**
 * \brief Zeroes bytes of buffer equal to length of IP and TP headers
 * \return uint32_t Number of zeroed bytes
 */
uint32_t _create_headers(char* buff, const NInternet_Protocol ip, const NTransport_Protocol tp);

/**
 * \brief Fills headers in buffer with message metadata
 * \remark Currently returns false when any combination other than UDP/IPv4 is provided
 * \return true when data is ok, message can be processed
 */
bool _fill_headers(char* buff, const NInternet_Protocol ip, const NTransport_Protocol tp,
				   const TIP_Address_Container& source, const TIP_Address_Container& destination,
				   const uint32_t message_length);

/**
 * \brief Calculates the IPv4 header checksum and leaves the UDP checksum disabled.
 * \remark UDP checksum 0 is legal for IPv4 and keeps the minimal stack independent of payload length during header
 * creation.
 */
bool _calculate_header_checksums(char* buff, const NInternet_Protocol ip, const NTransport_Protocol tp,
								 const TIP_Address_Container& source, const TIP_Address_Container& destination,
								 const char* message, const uint32_t message_length);

/**
 * \brief Creates headers in buffer and fills them with message metadata
 * \remark Message is passed in for diagnostic/debugging, unused parameter in standard operations
 * \return uint32_t combined length of headers
 */
uint32_t _make_headers(char* buff, const NInternet_Protocol ip, const NTransport_Protocol tp,
					   const TIP_Address_Container& source, const TIP_Address_Container& destination,
					   const char* message, const uint32_t message_length);

/**
 * \brief Verifies the IPv4 header checksum.
 * \remark UDP checksum verification is intentionally omitted because this stack emits checksum 0.
 */
bool _verify_header_checksums(const char* headers, const NInternet_Protocol ip, const uint32_t iph_length,
							  const NTransport_Protocol tp);