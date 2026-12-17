#include "plugin/tempo/prodj-listener.hpp"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#else
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#include <cerrno>
#include <cstring>
#ifdef __APPLE__
#include <net/if_dl.h>
#elif defined(__linux__)
#include <netpacket/packet.h>
#endif
#endif

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <utility>

namespace pm::prodj {

namespace {

#ifdef _WIN32
using Socket = SOCKET;
constexpr Socket kNoSocket = INVALID_SOCKET;

void closeSocket(Socket s)
{
	closesocket(s);
}

int lastError()
{
	return WSAGetLastError();
}

uint32_t maskFromPrefix(unsigned prefix)
{
	return prefix == 0 ? 0 : prefix >= 32 ? 0xffffffffu : ~((1u << (32 - prefix)) - 1);
}

std::string utf8(const wchar_t *text)
{
	const int size = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
	if (size <= 1) {
		return {};
	}
	std::string out((size_t)size - 1, '\0');
	WideCharToMultiByte(CP_UTF8, 0, text, -1, out.data(), size, nullptr, nullptr);
	return out;
}

// Winsock needs starting once per user; each call is counted.
struct WinsockUser {
	bool ok = false;
	WinsockUser()
	{
		WSADATA data;
		ok = WSAStartup(MAKEWORD(2, 2), &data) == 0;
	}
	~WinsockUser()
	{
		if (ok) {
			WSACleanup();
		}
	}
};
#else
using Socket = int;
constexpr Socket kNoSocket = -1;

void closeSocket(Socket s)
{
	close(s);
}

int lastError()
{
	return errno;
}
#endif

// The program holding a UDP port, e.g. "rekordbox.exe"; empty if unknown.
std::string portOwner(uint16_t port)
{
#ifdef _WIN32
	ULONG size = 0;
	GetExtendedUdpTable(nullptr, &size, FALSE, AF_INET, UDP_TABLE_OWNER_PID, 0);
	std::vector<uint8_t> buffer(size);
	if (size == 0 ||
	    GetExtendedUdpTable(buffer.data(), &size, FALSE, AF_INET, UDP_TABLE_OWNER_PID, 0) != NO_ERROR) {
		return {};
	}
	const auto *table = (const MIB_UDPTABLE_OWNER_PID *)buffer.data();
	for (DWORD i = 0; i < table->dwNumEntries; ++i) {
		const MIB_UDPROW_OWNER_PID &row = table->table[i];
		if (ntohs((u_short)row.dwLocalPort) != port) {
			continue;
		}
		HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, row.dwOwningPid);
		if (!process) {
			return {};
		}
		wchar_t path[MAX_PATH];
		DWORD length = MAX_PATH;
		std::string name;
		if (QueryFullProcessImageNameW(process, 0, path, &length)) {
			name = utf8(path);
			const size_t slash = name.find_last_of("\\/");
			if (slash != std::string::npos) {
				name = name.substr(slash + 1);
			}
		}
		CloseHandle(process);
		return name;
	}
#else
	(void)port;
#endif
	return {};
}

// Pioneer's own software (rekordbox, its PRO DJ LINK service) opens the
// ports without sharing, so nothing else on the computer can listen.
bool isPioneerSoftware(const std::string &program)
{
	std::string lower = program;
	std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return (char)std::tolower(c); });
	return lower.find("rekordbox") != std::string::npos || lower.find("psvlink") != std::string::npos;
}

// A UDP socket on `port` of every interface, shared with other programs
// (rekordbox) that listen there too.
Socket openPort(uint16_t port, std::string &error)
{
	const Socket s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
	if (s == kNoSocket) {
		error = "socket() failed (" + std::to_string(lastError()) + ")";
		return kNoSocket;
	}
	const int on = 1;
	setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char *)&on, sizeof on);
#ifdef SO_REUSEPORT
	// macOS and Linux: needed for several sockets to share the port.
	setsockopt(s, SOL_SOCKET, SO_REUSEPORT, (const char *)&on, sizeof on);
#endif
	setsockopt(s, SOL_SOCKET, SO_BROADCAST, (const char *)&on, sizeof on);

	sockaddr_in addr{};
	addr.sin_family = AF_INET;
	addr.sin_addr.s_addr = htonl(INADDR_ANY);
	addr.sin_port = htons(port);
	if (bind(s, (const sockaddr *)&addr, sizeof addr) != 0) {
		const int code = lastError();
		const std::string owner = portOwner(port);
		error = "port " + std::to_string(port) + " is taken by " +
			(owner.empty() ? "another program (" + std::to_string(code) + ")" : owner);
		if (isPioneerSoftware(owner)) {
			error += ", which doesn't share it. On the same computer as rekordbox, turn on Link in rekordbox "
				 "and follow Ableton Link instead";
		}
		closeSocket(s);
		return kNoSocket;
	}
	return s;
}

double secondsBetween(uint64_t from, uint64_t to)
{
	return to >= from ? (double)(to - from) * 1e-9 : 0.0;
}

} // namespace

// --- Network interfaces --------------------------------------------------------

std::string formatIp(uint32_t ip)
{
	char text[16];
	std::snprintf(text, sizeof text, "%u.%u.%u.%u", (ip >> 24) & 0xff, (ip >> 16) & 0xff, (ip >> 8) & 0xff,
		      ip & 0xff);
	return text;
}

std::optional<uint32_t> parseIp(const std::string &text)
{
	uint32_t ip = 0;
	int parts = 0;
	size_t i = 0;
	while (parts < 4) {
		size_t digits = 0;
		unsigned value = 0;
		while (i < text.size() && text[i] >= '0' && text[i] <= '9' && digits < 3) {
			value = value * 10 + (unsigned)(text[i] - '0');
			++i;
			++digits;
		}
		if (digits == 0 || value > 255) {
			return std::nullopt;
		}
		ip = (ip << 8) | value;
		if (++parts < 4) {
			if (i >= text.size() || text[i] != '.') {
				return std::nullopt;
			}
			++i;
		}
	}
	if (i != text.size()) {
		return std::nullopt;
	}
	return ip;
}

std::vector<Interface> listInterfaces()
{
	std::vector<Interface> out;
#ifdef _WIN32
	ULONG size = 16 * 1024;
	std::vector<uint8_t> buffer;
	ULONG result = ERROR_BUFFER_OVERFLOW;
	for (int attempt = 0; attempt < 3 && result == ERROR_BUFFER_OVERFLOW; ++attempt) {
		buffer.resize(size);
		result = GetAdaptersAddresses(AF_INET,
					      GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER,
					      nullptr, (IP_ADAPTER_ADDRESSES *)buffer.data(), &size);
	}
	if (result != NO_ERROR) {
		return out;
	}
	for (auto *a = (IP_ADAPTER_ADDRESSES *)buffer.data(); a; a = a->Next) {
		if (a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) {
			continue;
		}
		for (auto *u = a->FirstUnicastAddress; u; u = u->Next) {
			if (u->Address.lpSockaddr->sa_family != AF_INET) {
				continue;
			}
			Interface i;
			i.name = utf8(a->FriendlyName);
			i.ip = ntohl(((const sockaddr_in *)u->Address.lpSockaddr)->sin_addr.s_addr);
			i.mask = maskFromPrefix(u->OnLinkPrefixLength);
			if (a->PhysicalAddressLength == 6) {
				std::copy_n(a->PhysicalAddress, 6, i.mac.begin());
			}
			out.push_back(i);
		}
	}
#else
	ifaddrs *list = nullptr;
	if (getifaddrs(&list) != 0) {
		return out;
	}
	for (ifaddrs *a = list; a; a = a->ifa_next) {
		if (!a->ifa_addr || a->ifa_addr->sa_family != AF_INET || !(a->ifa_flags & IFF_UP) ||
		    (a->ifa_flags & IFF_LOOPBACK)) {
			continue;
		}
		Interface i;
		i.name = a->ifa_name;
		i.ip = ntohl(((const sockaddr_in *)a->ifa_addr)->sin_addr.s_addr);
		if (a->ifa_netmask) {
			i.mask = ntohl(((const sockaddr_in *)a->ifa_netmask)->sin_addr.s_addr);
		}
		out.push_back(i);
	}
	// The MAC comes from the link-layer entry of the same name.
	for (ifaddrs *a = list; a; a = a->ifa_next) {
		if (!a->ifa_addr) {
			continue;
		}
		const uint8_t *mac = nullptr;
#ifdef __APPLE__
		if (a->ifa_addr->sa_family == AF_LINK) {
			const auto *dl = (const sockaddr_dl *)a->ifa_addr;
			if (dl->sdl_alen == 6) {
				mac = (const uint8_t *)LLADDR(dl);
			}
		}
#elif defined(__linux__)
		if (a->ifa_addr->sa_family == AF_PACKET) {
			const auto *ll = (const sockaddr_ll *)a->ifa_addr;
			if (ll->sll_halen == 6) {
				mac = ll->sll_addr;
			}
		}
#endif
		if (!mac) {
			continue;
		}
		for (Interface &i : out) {
			if (i.name == a->ifa_name) {
				std::copy_n(mac, 6, i.mac.begin());
			}
		}
	}
	freeifaddrs(list);
#endif
	return out;
}

// --- Listener ------------------------------------------------------------------

struct Listener::Sockets {
#ifdef _WIN32
	WinsockUser winsock;
#endif
	// Announce (50000), beat (50001), status (50002, virtual player only).
	std::array<Socket, 3> socket{kNoSocket, kNoSocket, kNoSocket};

	~Sockets()
	{
		for (Socket s : socket) {
			if (s != kNoSocket) {
				closeSocket(s);
			}
		}
	}
};

constexpr uint16_t kPorts[3] = {kAnnouncePort, kBeatPort, kStatusPort};

Listener::Listener(Clock clock, Callback callback) : clock_(std::move(clock)), callback_(std::move(callback)) {}

Listener::~Listener()
{
	stop();
}

bool Listener::start(const ListenerConfig &config)
{
	stop();
	config_ = config;
	interfaces_ = listInterfaces();

	auto sockets = std::make_unique<Sockets>();
	std::string error;
#ifdef _WIN32
	if (!sockets->winsock.ok) {
		error = "Winsock did not start";
	}
#endif
	// Beats (50001) are what the clock needs. Keep-alives (50000) only name
	// the devices, so without them it still runs, with a note; Pioneer's
	// PRO DJ LINK service holds that port on computers with its drivers.
	std::string note;
	if (error.empty()) {
		std::string announceError;
		sockets->socket[0] = openPort(kPorts[0], announceError);
		if (sockets->socket[0] == kNoSocket) {
			note = "no device names: " + announceError;
		}
	}
	const int count = config.virtualPlayer ? 3 : 2;
	for (int i = 1; i < count && error.empty(); ++i) {
		sockets->socket[(size_t)i] = openPort(kPorts[i], error);
	}

	std::lock_guard lock(mutex_);
	network_.clear();
	network_.setFixedPlayer(config.player);
	announceOn_.reset();
	keepAlive_.clear();
	lastAnnounceNs_ = 0;
	if (!error.empty()) {
		error_ = error;
		running_ = false;
		return false;
	}
	if (config.virtualPlayer && config.interfaceIp) {
		for (const Interface &i : interfaces_) {
			if (i.ip == config.interfaceIp) {
				announceOn_ = i;
			}
		}
	}
	error_ = note;
	running_ = true;
	sockets_ = std::move(sockets);
	stopping_ = false;
	thread_ = std::thread([this] { run(); });
	return true;
}

void Listener::stop()
{
	stopping_ = true;
	if (thread_.joinable()) {
		thread_.join();
	}
	sockets_.reset();
	std::lock_guard lock(mutex_);
	running_ = false;
}

ListenerState Listener::state() const
{
	const uint64_t ns = clock_();
	std::lock_guard lock(mutex_);
	ListenerState s;
	s.running = running_;
	s.error = error_;
	// followed() only updates which player sticks; the next packet would
	// compute the same.
	Network &network = const_cast<Network &>(network_);
	s.followed = network.followed(ns, &s.reason);
	if (const Player *p = network_.player(s.followed)) {
		s.model = p->model;
		if (p->trackBpm > 0.0) {
			s.bpm = effectiveBpm(p->trackBpm, p->pitch);
		}
		s.playing = network_.playing(*p, ns);
	}
	s.devices = network_.deviceCount(ns);
	s.status = network_.hasStatus(ns);
	s.announcing = !keepAlive_.empty();
	if (announceOn_) {
		s.interfaceName = announceOn_->name;
	}
	return s;
}

void Listener::setError(const std::string &error)
{
	std::lock_guard lock(mutex_);
	error_ = error;
}

void Listener::run()
{
	while (!stopping_) {
		fd_set readable;
		FD_ZERO(&readable);
		Socket highest = 0;
		for (Socket s : sockets_->socket) {
			if (s != kNoSocket) {
				FD_SET(s, &readable);
				highest = std::max(highest, s);
			}
		}
		timeval timeout{0, kPollMs * 1000};
		// The first argument is ignored on Windows.
		const int ready = select((int)highest + 1, &readable, nullptr, nullptr, &timeout);
		if (ready < 0) {
#ifndef _WIN32
			if (errno == EINTR) {
				continue;
			}
#endif
			setError("select() failed (" + std::to_string(lastError()) + ")");
			break;
		}
		for (int i = 0; i < 3 && ready > 0; ++i) {
			const Socket s = sockets_->socket[(size_t)i];
			if (s != kNoSocket && FD_ISSET(s, &readable)) {
				receive(i, kPorts[i]);
			}
		}
		if (config_.virtualPlayer) {
			announce(clock_());
		}
	}
}

void Listener::receive(int index, uint16_t port)
{
	uint8_t buffer[2048];
	sockaddr_in from{};
	socklen_t fromSize = sizeof from;
	const auto size = recvfrom(sockets_->socket[(size_t)index], (char *)buffer, (int)sizeof buffer, 0,
				   (sockaddr *)&from, &fromSize);
	if (size <= 0) {
		// Windows reports an ICMP "port unreachable" from an earlier send
		// here; nothing to read either way.
		return;
	}
	const uint64_t ns = clock_();
	const uint32_t source = ntohl(from.sin_addr.s_addr);
	std::optional<Event> event;
	{
		std::lock_guard lock(mutex_);
		// Our own keep-alive comes back to us.
		if (port == kAnnouncePort && !keepAlive_.empty() && (size_t)size == keepAlive_.size() &&
		    std::equal(keepAlive_.begin(), keepAlive_.end(), buffer)) {
			return;
		}
		if (config_.interfaceIp) {
			const auto it = std::find_if(interfaces_.begin(), interfaces_.end(),
						     [&](const Interface &i) { return i.ip == config_.interfaceIp; });
			if (it != interfaces_.end() && !it->contains(source)) {
				return; // another network
			}
		} else if (config_.virtualPlayer && !announceOn_ && hasMagic(buffer, (size_t)size)) {
			// Any interface: announce on the one the first device is on.
			for (const Interface &i : interfaces_) {
				if (i.contains(source)) {
					announceOn_ = i;
					break;
				}
			}
		}
		event = network_.receive(port, buffer, (size_t)size, ns);
	}
	if (event && callback_) {
		callback_(*event, ns);
	}
}

void Listener::announce(uint64_t ns)
{
	std::vector<uint8_t> packet;
	uint32_t broadcast = 0;
	{
		std::lock_guard lock(mutex_);
		if (!announceOn_ || (lastAnnounceNs_ && secondsBetween(lastAnnounceNs_, ns) < kKeepAliveSeconds)) {
			return;
		}
		lastAnnounceNs_ = ns;
		keepAlive_ = makeKeepAlive(config_.virtualNumber, config_.virtualName, announceOn_->mac,
					   announceOn_->ip);
		packet = keepAlive_;
		broadcast = announceOn_->broadcast();
	}
	sockaddr_in to{};
	to.sin_family = AF_INET;
	to.sin_addr.s_addr = htonl(broadcast);
	to.sin_port = htons(kAnnouncePort);
	// Any of our sockets can send; the keep-alive port may be someone else's.
	const Socket from = sockets_->socket[0] != kNoSocket ? sockets_->socket[0] : sockets_->socket[1];
	if (sendto(from, (const char *)packet.data(), (int)packet.size(), 0, (const sockaddr *)&to,
		   sizeof to) < 0) {
		setError("could not announce the virtual player (" + std::to_string(lastError()) + ")");
	}
}

} // namespace pm::prodj
