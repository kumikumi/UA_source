#include <algorithm>
#include <cstring>
#include <SDL3/SDL_timer.h>
#include "enet/enet.h"

#if !defined(_WIN32)
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <unistd.h>
#endif

#include "lan.h"
#include "session.h"
#include "../fmtlib/printf.h"

namespace Net
{

namespace
{

// A question and its answer begin with their own four bytes, which ENet
// takes for no peer of a host's, and the protocol's version: answers of
// another aren't read
constexpr uint8_t LAN_QUESTION[4] = {'U', 'A', 'L', 'Q'};
constexpr uint8_t LAN_ANSWER[4] = {'U', 'A', 'L', 'A'};
constexpr uint8_t LAN_PROTOCOL = 1;

// A question is this long, zeros after its token, and no answer is longer:
// a server answers none smaller, so that no one can have it send more to
// another address than they sent it
constexpr size_t LAN_QUESTION_SIZE = 160;

// The longest texts an answer gives, which keep it under the question's size
constexpr size_t LAN_VERSION_MAX = 24;
constexpr size_t LAN_NAME_MAX = 24;
constexpr size_t LAN_LEVEL_NAME_MAX = 64;

// Asked again this often; a game that hasn't answered for this long, two
// questions and some, is gone
constexpr uint64_t LAN_ASK_MS = 3000;
constexpr uint64_t LAN_FORGET_MS = 7000;

// Answers taken at most in an update
constexpr int LAN_READS_MAX = 64;

void PutU32(std::string &out, uint32_t v)
{
    for (int b = 0; b < 4; b++)
        out += (char)((v >> (8 * b)) & 0xFF);
}

uint32_t GetU32(const uint8_t *data)
{
    return data[0] | (data[1] << 8) | (data[2] << 16) | ((uint32_t)data[3] << 24);
}

void PutText(std::string &out, const std::string &text, size_t max)
{
    size_t size = std::min(text.size(), max);
    out += (char)size;
    out.append(text, 0, size);
}

bool GetText(const uint8_t *&data, const uint8_t *end, std::string &out)
{
    if ( data >= end || end - data < 1 + data[0] )
        return false;

    out.assign((const char *)data + 1, data[0]);
    data += 1 + data[0];
    return true;
}

bool Begins(const uint8_t *data, size_t size, const uint8_t (&magic)[4])
{
    return size >= 5 && memcmp(data, magic, 4) == 0;
}

}

std::string LanGame::Write() const
{
    std::string out;
    PutText(out, Version, LAN_VERSION_MAX);
    PutText(out, Name, LAN_NAME_MAX);
    out += (char)(Level & 0xFF);
    out += (char)((Level >> 8) & 0xFF);
    PutText(out, LevelName, LAN_LEVEL_NAME_MAX);
    out += (char)Players;
    out += (char)MaxPlayers;
    out += (char)(Started ? 1 : 0);
    return out;
}

bool LanGame::Read(const uint8_t *data, size_t size)
{
    const uint8_t *end = data + size;
    LanGame game;

    if ( !GetText(data, end, game.Version) || !GetText(data, end, game.Name) || end - data < 2 )
        return false;

    game.Level = data[0] | (data[1] << 8);
    data += 2;

    if ( !GetText(data, end, game.LevelName) || end - data < 3 )
        return false;

    game.Players = data[0];
    game.MaxPlayers = data[1];
    game.Started = (data[2] & 1) != 0;

    *this = game;
    return true;
}

bool AnswerLanQuestion(const uint8_t *data, size_t size, uint64_t serverId, const std::string &game, std::string &answer)
{
    answer.clear();

    if ( !Begins(data, size, LAN_QUESTION) )
        return false;

    if ( data[4] != LAN_PROTOCOL || size < 9 )
        return true;

    answer.append((const char *)LAN_ANSWER, 4);
    answer += (char)LAN_PROTOCOL;
    answer.append((const char *)data + 5, 4); // The question's token
    PutU32(answer, serverId & 0xFFFFFFFF);
    PutU32(answer, serverId >> 32);
    answer += game;

    if ( answer.size() > size )
        answer.clear();

    return true;
}

std::string MachineName()
{
    char name[256] = {};

    if ( gethostname(name, sizeof(name) - 1) != 0 )
        return std::string();

    // Not its domain's
    std::string out = name;
    return out.substr(0, out.find('.'));
}

struct LanFinder::Socket
{
    ENetSocket Handle = ENET_SOCKET_NULL;
};

LanFinder::LanFinder() : _socket(new Socket)
{
    EnetUse();

    ENetAddress any;
    any.host = ENET_HOST_ANY;
    any.port = 0;

    _socket->Handle = enet_socket_create(ENET_SOCKET_TYPE_DATAGRAM);

    if ( _socket->Handle != ENET_SOCKET_NULL )
    {
        enet_socket_set_option(_socket->Handle, ENET_SOCKOPT_NONBLOCK, 1);
        enet_socket_set_option(_socket->Handle, ENET_SOCKOPT_BROADCAST, 1);

        if ( enet_socket_bind(_socket->Handle, &any) < 0 )
        {
            enet_socket_destroy(_socket->Handle);
            _socket->Handle = ENET_SOCKET_NULL;
        }
    }

    Ask();
}

LanFinder::~LanFinder()
{
    if ( _socket->Handle != ENET_SOCKET_NULL )
        enet_socket_destroy(_socket->Handle);

    EnetRelease();
}

void LanFinder::Refresh()
{
    _games.clear();
    Ask();
}

// The question to every port games are hosted on, at every address of the
// local network: its broadcast, each network's this machine is on, and
// this machine's own
void LanFinder::Ask()
{
    _nextAsk = SDL_GetTicks() + LAN_ASK_MS;

    if ( _socket->Handle == ENET_SOCKET_NULL )
        return;

    std::vector<uint32_t> hosts = {ENET_HOST_BROADCAST};

    ENetAddress loopback;
    if ( enet_address_set_host_ip(&loopback, "127.0.0.1") == 0 )
        hosts.push_back(loopback.host);

#if !defined(_WIN32)
    // The broadcast of only the network the system routes to first
    // otherwise
    struct ifaddrs *interfaces = NULL;

    if ( getifaddrs(&interfaces) == 0 )
    {
        for (struct ifaddrs *i = interfaces; i; i = i->ifa_next)
        {
            if ( !i->ifa_broadaddr || i->ifa_broadaddr->sa_family != AF_INET || !(i->ifa_flags & IFF_BROADCAST) ||
                 !(i->ifa_flags & IFF_UP) || (i->ifa_flags & IFF_LOOPBACK) )
                continue;

            uint32_t host = ((const struct sockaddr_in *)i->ifa_broadaddr)->sin_addr.s_addr;

            if ( std::find(hosts.begin(), hosts.end(), host) == hosts.end() )
                hosts.push_back(host);
        }

        freeifaddrs(interfaces);
    }
#endif

    std::string question((const char *)LAN_QUESTION, 4);
    question += (char)LAN_PROTOCOL;
    PutU32(question, (uint32_t)SDL_GetTicks());
    question.resize(LAN_QUESTION_SIZE, '\0');

    ENetBuffer buffer;
    buffer.data = (void *)question.data();
    buffer.dataLength = question.size();

    for ( uint32_t host : hosts )
    {
        for (uint16_t port = DEFAULT_PORT; port < DEFAULT_PORT + LAN_PORTS; port++)
        {
            ENetAddress to;
            to.host = host;
            to.port = port;
            enet_socket_send(_socket->Handle, &to, &buffer, 1);
        }
    }
}

void LanFinder::Update()
{
    uint64_t now = SDL_GetTicks();

    if ( _socket->Handle != ENET_SOCKET_NULL )
    {
        for (int reads = 0; reads < LAN_READS_MAX; reads++)
        {
            uint8_t data[ENET_PROTOCOL_MAXIMUM_MTU];
            ENetBuffer buffer;
            buffer.data = data;
            buffer.dataLength = sizeof(data);

            ENetAddress from;
            int size = enet_socket_receive(_socket->Handle, &from, &buffer, 1);

            // Nothing more; an error, as a port that told the question no
            // one listens there, is the one answer's only
            if ( size == 0 )
                break;

            if ( size < 0 || !Begins(data, size, LAN_ANSWER) || data[4] != LAN_PROTOCOL || size < 17 )
                continue;

            Found found;
            found.Ping = std::min<uint32_t>((uint32_t)now - GetU32(data + 5), 9999);
            found.Id = GetU32(data + 9) | ((uint64_t)GetU32(data + 13) << 32);
            found.Heard = now;

            if ( !found.Game.Read(data + 17, size - 17) )
                continue;

            char ip[64] = {};
            if ( enet_address_get_host_ip(&from, ip, sizeof(ip)) != 0 )
                continue;

            found.Address = fmt::sprintf("%s:%d", ip, (int)from.port);

            // A server that answered at several addresses is listed at the
            // one it answered at first
            auto known = std::find_if(_games.begin(), _games.end(), [&found](const Found &f) { return f.Id == found.Id; });

            if ( known == _games.end() )
            {
                _games.push_back(found);
            }
            else
            {
                found.Address = known->Address;
                *known = found;
            }
        }
    }

    _games.erase(std::remove_if(_games.begin(), _games.end(), [now](const Found &f) { return now - f.Heard > LAN_FORGET_MS; }),
                 _games.end());

    if ( now >= _nextAsk )
        Ask();
}

}
