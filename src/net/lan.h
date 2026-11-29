#ifndef NET_LAN_H_INCLUDED
#define NET_LAN_H_INCLUDED

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace Net
{

// Finding the games hosted on the local network, as the multiplayer menu
// lists them: whoever looks broadcasts a question to the ports games are
// hosted on, DEFAULT_PORT and the few after it, and every server answers
// from its game's port (Session::SetLanAnswer) with what it is. The
// address an answer came from is the one to join.

// How many ports, from DEFAULT_PORT on, are asked
constexpr uint16_t LAN_PORTS = 8;

// What a server tells those who look
struct LanGame
{
    std::string Version; // The server's Net::VERSION: a game of another can't be joined
    std::string Name;    // Who hosts it, or the machine's name when no one does
    int Level = 0;
    std::string LevelName;
    uint8_t Players = 0; // In the lobby, or in the game
    uint8_t MaxPlayers = 0;
    bool Started = false; // The game runs: those who join watch it first

    std::string Write() const;
    bool Read(const uint8_t *data, size_t size);
};

// A datagram that came to a hosting session's port, before ENet reads it:
// true when it's a question from a LanFinder, which goes no further, and
// then the answer to send back, of the game (as LanGame::Write wrote it)
// and the server's id, if there's one to send
bool AnswerLanQuestion(const uint8_t *data, size_t size, uint64_t serverId, const std::string &game, std::string &answer);

// This machine's name, as a server without a host goes by
std::string MachineName();

// Looks for the games on the local network: asks at once, and again every
// few seconds while it's updated
class LanFinder
{
public:
    struct Found
    {
        std::string Address; // As Client::Connect takes it: "a.b.c.d:port"
        LanGame Game;
        uint64_t Id = 0;    // The server's, the same at each of its addresses
        uint32_t Ping = 0;  // Milliseconds, there and back
        uint64_t Heard = 0; // When it last answered (SDL_GetTicks)
    };

    LanFinder();
    ~LanFinder();

    LanFinder(const LanFinder &) = delete;
    LanFinder &operator=(const LanFinder &) = delete;

    // Forgets the games found and asks again at once
    void Refresh();

    // Takes the answers that came, asks again when it's time, and forgets
    // the games that stopped answering
    void Update();

    // In the order they were found
    const std::vector<Found> &Games() const { return _games; }

protected:
    struct Socket;

    void Ask();

    std::unique_ptr<Socket> _socket;
    std::vector<Found> _games;
    uint64_t _nextAsk = 0;
};

}

#endif
