#include <stdfile.h>
#include <stdstring.h>

#include <oled.h>

#include <drivers/bridges/inet_defs.h>
#include <process/process_manager.h>

/**
 * \brief Minimal NTPv4 client running over the SLIP driver.
 * \remark The task owns DEV:oled and opens DEV:slip directly. No other optional userspace task is expected to run.
 */
namespace {

constexpr uint32_t NTP_PORT = 123;
constexpr uint32_t NTP_CLIENT_PORT = 12345;
constexpr uint32_t NTP_PACKET_SIZE = 48;
constexpr uint32_t NTP_EPOCH_OFFSET = 2208988800u; // Seconds between 1900-01-01 and 1970-01-01

constexpr uint8_t NTP_CLIENT_IP[4] = { 192, 168, 0, 2 };
constexpr uint8_t NTP_SERVER_IP[4] = { 192, 168, 0, 1 };

// The system timer runs at 1 MHz and is configured with a load value of 0x80 (128 us per tick), so there are 7812.5 ticks per second.
constexpr uint32_t TICKS_PER_SECOND_NUMERATOR = 15625; // Ticks per second scaled by two (7812.5)
constexpr uint32_t SECONDS_PER_SYNC = 60;
constexpr uint32_t SECONDS_BETWEEN_RETRIES = 2;
constexpr uint32_t SECONDS_FOR_DISPLAY_REFRESH = 1;

constexpr uint32_t SYNC_INTERVAL_TICKS = (SECONDS_PER_SYNC * TICKS_PER_SECOND_NUMERATOR) / 2; // 60 s in ticks
constexpr uint32_t RETRY_INTERVAL_TICKS = (SECONDS_BETWEEN_RETRIES * TICKS_PER_SECOND_NUMERATOR) / 2; // 2 s in ticks
constexpr uint32_t REPLY_TIMEOUT_TICKS = (SECONDS_BETWEEN_RETRIES * TICKS_PER_SECOND_NUMERATOR) / 2; // 2 s in ticks
constexpr uint32_t POLL_SLEEP_TICKS = 8; // About 10 ms in ticks
constexpr uint32_t DISPLAY_SLEEP_TICKS = (SECONDS_FOR_DISPLAY_REFRESH * TICKS_PER_SECOND_NUMERATOR) / 2; // About 1 s in ticks

constexpr uint8_t NTP_MODE_CLIENT = 3;
constexpr uint8_t NTP_MODE_SERVER = 4;
constexpr uint8_t NTP_VERSION = 4;

// OLED layout rows: the panel is 128x32 pixels with 6x8 character cells.
constexpr int OLED_DATE_LINE = 0;
constexpr int OLED_TIME_LINE = 10;
constexpr int OLED_STATUS_LINE = 20;

/**
 * \brief Stores a 32-bit value in network byte order.
 * \param target Destination with at least four bytes.
 * \param value Value to store.
 */
void Put_U32_Network(char* target, const uint32_t value) {
    target[0] = static_cast<char>((value >> 24) & 0xFF);
    target[1] = static_cast<char>((value >> 16) & 0xFF);
    target[2] = static_cast<char>((value >> 8) & 0xFF);
    target[3] = static_cast<char>(value & 0xFF);
}

/**
 * \brief Loads a 32-bit value stored in network byte order.
 * \param source Source with at least four bytes.
 * \return Host byte order value.
 */
uint32_t Get_U32_Network(const char* source) {
    return (static_cast<uint32_t>(static_cast<uint8_t>(source[0])) << 24) |
           (static_cast<uint32_t>(static_cast<uint8_t>(source[1])) << 16) |
           (static_cast<uint32_t>(static_cast<uint8_t>(source[2])) << 8) |
           static_cast<uint32_t>(static_cast<uint8_t>(source[3]));
}

/**
 * \brief Copies a four-byte IPv4 address.
 * \param target Destination address.
 * \param source Source address.
 */
void Copy_Address(uint8_t* target, const uint8_t* source) {
    for (uint32_t i = 0; i < 4; i++)
        target[i] = source[i];
}

/**
 * \brief Converts a Unix day count to a civil date.
 * \param days Days since 1970-01-01.
 * \param year Output year.
 * \param month Output month (1-12).
 * \param day Output day of month (1-31).
 * \remark Uses the standard era-based civil calendar algorithm so no libc time support is required.
 */
void Civil_From_Days(const int32_t days, uint32_t& year, uint32_t& month, uint32_t& day) {
    const int32_t z = days + 719468;
    const int32_t era = (z >= 0 ? z : z - 146096) / 146097;
    const uint32_t doe = static_cast<uint32_t>(z - era * 146097);
    const uint32_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const int32_t y = static_cast<int32_t>(yoe) + era * 400;
    const uint32_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const uint32_t mp = (5 * doy + 2) / 153;

    day = doy - (153 * mp + 2) / 5 + 1;
    month = (mp < 10) ? (mp + 3) : (mp - 9);
    year = static_cast<uint32_t>(y + ((month <= 2) ? 1 : 0));
}

/**
 * \brief Formats Unix time as a date and a UTC time string.
 * \param unix_seconds Seconds since 1970-01-01 00:00:00 UTC.
 * \param date Output buffer for "YYYY-MM-DD" (11 bytes including the terminator).
 * \param time Output buffer for "HH:MM:SS UTC" (13 bytes including the terminator).
 */
void Format_Utc(const uint32_t unix_seconds, char* date, char* time) {
    const uint32_t days = unix_seconds / 86400;
    const uint32_t seconds_of_day = unix_seconds % 86400;
    const uint32_t hours = seconds_of_day / 3600;
    const uint32_t minutes = (seconds_of_day % 3600) / 60;
    const uint32_t seconds = seconds_of_day % 60;

    uint32_t year = 0;
    uint32_t month = 0;
    uint32_t day = 0;
    Civil_From_Days(static_cast<int32_t>(days), year, month, day);

    date[0] = static_cast<char>('0' + (year / 1000) % 10);
    date[1] = static_cast<char>('0' + (year / 100) % 10);
    date[2] = static_cast<char>('0' + (year / 10) % 10);
    date[3] = static_cast<char>('0' + year % 10);
    date[4] = '-';
    date[5] = static_cast<char>('0' + (month / 10) % 10);
    date[6] = static_cast<char>('0' + month % 10);
    date[7] = '-';
    date[8] = static_cast<char>('0' + (day / 10) % 10);
    date[9] = static_cast<char>('0' + day % 10);
    date[10] = '\0';

    time[0] = static_cast<char>('0' + (hours / 10) % 10);
    time[1] = static_cast<char>('0' + hours % 10);
    time[2] = ':';
    time[3] = static_cast<char>('0' + (minutes / 10) % 10);
    time[4] = static_cast<char>('0' + minutes % 10);
    time[5] = ':';
    time[6] = static_cast<char>('0' + (seconds / 10) % 10);
    time[7] = static_cast<char>('0' + seconds % 10);
    time[8] = ' ';
    time[9] = 'U';
    time[10] = 'T';
    time[11] = 'C';
    time[12] = '\0';
}

/**
 * \brief Displays a two-line status message.
 * \param display Target display.
 * \param first First line.
 * \param second Second line.
 * \remark The panel is 128x32 pixels, so the two lines use the date and the status rows.
 */
void Show_Status(COLED_Display& display, const char* first, const char* second) {
    // Do not Clear() here: Clear() flips an empty buffer to the panel, so the
    // display goes black between that flip and the flip that draws the text.
    // With several diagnostics in a row this looks like a dead/blank screen.
    display.Put_String(0, OLED_DATE_LINE, first);
    if (second)
        display.Put_String(0, OLED_STATUS_LINE, second);

    display.Flip();
}

// Progress reporting for the query routine. main() points this at its display so
// a stall can be narrowed down to a specific call without guessing from a blank panel.
COLED_Display* gDiagDisplay = nullptr;

void Show_Diag(const char* first, const char* second) {
    if (gDiagDisplay)
        Show_Status(*gDiagDisplay, first, second);
}

/**
 * \brief Builds an NTP client request.
 * \param packet Output packet of NTP_PACKET_SIZE bytes.
 * \param tick Current system tick used as a unique transmit timestamp.
 * \remark The transmit timestamp is only used to match the server's origin timestamp; no clock adjustment depends on it.
 */
void Build_Request(char* packet, const uint32_t tick) {
    bzero(packet, NTP_PACKET_SIZE);
    packet[0] = static_cast<char>((NTP_VERSION << 3) | NTP_MODE_CLIENT); // LI = 0

    Put_U32_Network(&packet[40], tick);
    Put_U32_Network(&packet[44], ~tick);
}

/**
 * \brief Checks whether a received packet is a usable NTP server response.
 * \param request Request whose transmit timestamp must be echoed as the origin timestamp.
 * \param response Candidate response packet.
 * \param length Number of received bytes.
 * \param unix_seconds Output transmit timestamp converted to Unix time.
 * \return True when the response passed all checks.
 * \remark Only the transmit timestamp T3 is used; no round-trip correction is applied.
 */
bool Parse_Response(const char* request, const char* response, const uint32_t length, uint32_t& unix_seconds) {
    if (length < NTP_PACKET_SIZE)
        return false;

    const uint8_t mode = static_cast<uint8_t>(response[0]) & 0x07;
    const uint8_t version = (static_cast<uint8_t>(response[0]) >> 3) & 0x07;
    const uint8_t stratum = static_cast<uint8_t>(response[1]);

    if (mode != NTP_MODE_SERVER)
        return false;

    if (version < 3 || version > NTP_VERSION)
        return false;

    if (stratum < 1 || stratum > 15)
        return false;

    for (uint32_t i = 0; i < 8; i++) {
        if (response[24 + i] != request[40 + i])
            return false;
    }

    const uint32_t ntp_seconds = Get_U32_Network(&response[40]);
    if (ntp_seconds < NTP_EPOCH_OFFSET)
        return false;

    unix_seconds = ntp_seconds - NTP_EPOCH_OFFSET;
    return true;
}

/**
 * \brief Sends one request and waits for a matching response.
 * \param socket Open DEV:slip handle.
 * \param unix_seconds Output synchronized Unix time.
 * \return True when a valid response was received.
 * \remark Retries use a fresh transmit timestamp, so delayed responses from an earlier attempt are rejected by the origin check.
 */
bool Query_Ntp(const uint32_t socket, uint32_t& unix_seconds) {
    char request[NTP_PACKET_SIZE];
    char response[64];

    for (uint32_t attempt = 0; attempt < 3; attempt++) {
        const uint32_t tick = get_tick_count();
        Build_Request(request, tick);

        // Show this before sending: touching the OLED over I2C between write()
        // and the first read() can overrun the MiniUART's 8-byte RX FIFO while
        // the host's reply is arriving, corrupting the frame.
        Show_Diag("NTP client", "sending request");
        if (write(socket, request, NTP_PACKET_SIZE) != NTP_PACKET_SIZE) {
            Show_Diag("NTP write failed", "check SLIP");
            return false;
        }

        const uint32_t deadline = get_tick_count() + REPLY_TIMEOUT_TICKS;
        while (static_cast<int32_t>(get_tick_count() - deadline) < 0) {
            const uint32_t received = read(socket, response, sizeof(response));

            if (received == static_cast<uint32_t>(-1))
                return false;

            if (received > 0 && Parse_Response(request, response, received, unix_seconds))
                return true;

            sleep(POLL_SLEEP_TICKS);
        }
    }

    return false;
}

} // namespace

/**
 * \brief Entry point of the NTP client task.
 * \remark Configures DEV:slip for 192.168.0.2:12345 <-> 192.168.0.1:123, then displays synchronized UTC time and re-syncs every minute.
 */
int main(int argc, char** argv) {
    COLED_Display display("DEV:oled");
    gDiagDisplay = &display;

    if (!display.Is_Opened()) {
        // There is no way to report a failure on a display that cannot be opened,
        // so just stop here instead of continuing with an unusable handle.
        sleep(Indefinite);
        return 1;
    }

    Show_Status(display, "NTP client", "opening DEV:slip");
    sleep(DISPLAY_SLEEP_TICKS);

    const uint32_t socket = open("DEV:slip", NFile_Open_Mode::Read_Write);
    if (socket == static_cast<uint32_t>(-1)) {
        Show_Status(display, "DEV:slip failed", "check driver");
        sleep(Indefinite);
        return 1;
    }

    // Keep each initialization step on the panel for one refresh period so it is
    // possible to tell exactly where startup stopped if the OLED appears frozen.
    Show_Status(display, "DEV:slip ready", "configuring");
    sleep(DISPLAY_SLEEP_TICKS);

    TSLIP_Socket_Config config;
    config.has_local = true;
    Copy_Address(config.local_ip, NTP_CLIENT_IP);
    config.local_port = NTP_CLIENT_PORT;

    config.has_remote = true;
    Copy_Address(config.remote_ip, NTP_SERVER_IP);
    config.remote_port = NTP_PORT;

    if (!ioctl(socket, NIOCtl_Operation::Set_Params, &config)) {
        Show_Status(display, "SLIP config failed", "no socket");
        sleep(Indefinite);
        return 2;
    }

    Show_Status(display, "SLIP ready", "querying NTP");
    sleep(DISPLAY_SLEEP_TICKS);

    bool synchronized = false;
    bool last_query_ok = false;
    uint32_t unix_at_sync = 0;
    uint32_t tick_at_sync = 0;
    uint32_t next_sync = get_tick_count();
    uint32_t retry_cycle = 0;

    while (true) {
        const uint32_t now = get_tick_count();

        if (!synchronized || static_cast<int32_t>(now - next_sync) >= 0) {
            uint32_t unix_seconds = 0;
            last_query_ok = Query_Ntp(socket, unix_seconds);
            Show_Diag(last_query_ok ? "NTP reply received" : "NTP no reply",
                      last_query_ok ? "clock updated" : "retrying");

            if (last_query_ok) {
                synchronized = true;
                unix_at_sync = unix_seconds;
                tick_at_sync = get_tick_count();
                next_sync = tick_at_sync + SYNC_INTERVAL_TICKS;
            }
            else {
                next_sync = get_tick_count() + RETRY_INTERVAL_TICKS;
            }
        }

        if (synchronized) {
            const uint32_t elapsed = ((get_tick_count() - tick_at_sync) * 2) / TICKS_PER_SECOND_NUMERATOR; // Seconds since the last successful sync
            char date[11];
            char time[13];

            Format_Utc(unix_at_sync + elapsed, date, time);

            display.Clear(false);
            display.Put_String(0, OLED_DATE_LINE, date);
            display.Put_String(0, OLED_TIME_LINE, time);
            display.Put_String(0, OLED_STATUS_LINE, last_query_ok ? "NTP synced" : "NTP retry");
            display.Flip();
        }
        else {
            // Alternate the second line so the panel visibly ticks even when no
            // server answers - a frozen panel and a stalled task look the same.
            retry_cycle++;
            // Both strings are the same length so stale pixels are not left behind
            // now that updates no longer clear the whole panel first.
            Show_Status(display, "NTP: no reply",
                        (retry_cycle & 1) ? "192.168.0.1:123" : "waiting reply..");
        }

        sleep(DISPLAY_SLEEP_TICKS);
    }

    return 0;
}
