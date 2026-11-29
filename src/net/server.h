#ifndef NET_SERVER_H_INCLUDED
#define NET_SERVER_H_INCLUDED

#include <cstdint>
#include <deque>
#include <memory>
#include <string>
#include <vector>

#include "session.h"
#include "../world/playerorder.h"
#include "../world/playercontrols.h"
#include "../world/viewstream.h"

struct z_stream_s;

namespace World { class Recorder; }

namespace Net
{

// What a network game's server and its clients send each other, to tell
// them from other sessions: change it whenever a message, or what's done
// with one, changes
constexpr const char *VERSION = "ua-net-10";

// What a client sends the server, each message beginning with its type,
// unpacked; on the reliable channel:
//
//   'K'  the key of the one who started the server from their menus (as
//        --lobby gave it): they start the game
//   'J'  a faction: u8 its owner (1-7), or 0 to only watch; in the lobby
//        the one they'll play, in the game the one they play from now on
//   'R'  ready to start, in the lobby: u8 1 or 0
//   'G'  start the game, from the lobby: only theirs who has the key
//   'M'  a message to everyone in the lobby: its text
//   'O'  an order, as World::PlayerOrder writes it
//   'P'  the game stands still, or goes on: u8 1 or 0; only theirs who
//        has the key
//   'W'  the game goes back a while, as the rewind key takes a level
//        back: only theirs who has the key
//   'A'  the level starts again: only theirs who has the key
//
// and every step, on the latest-only channel:
//
//   'C'  their controls: u8 how many, then that many as
//        World::PlayerControls writes them, the newest last: the last few
//        they made, so that those lost on the way come with the next
enum ClientMessage : uint8_t
{
    CLIENT_KEY = 'K',
    CLIENT_JOIN = 'J',
    CLIENT_READY = 'R',
    CLIENT_START = 'G',
    CLIENT_CHAT = 'M',
    CLIENT_ORDER = 'O',
    CLIENT_PAUSE = 'P',
    CLIENT_REWIND = 'W',
    CLIENT_RESTART = 'A',
    CLIENT_CONTROLS = 'C',
};

// What the server sends its clients besides the view's stream
// (World::ViewStream), on the same stream:
//
//   'L'  the lobby, whenever it changes: u8 flags (LOBBY_STARTED once the
//        game runs, LOBBY_PAUSED while it stands still), u16 the level, u8 the level's factions (a bit for each owner), the
//        level's name, u8 how many clients, then each: u32 the client,
//        u8 the faction they play or will (0 to watch), u8 flags
//        (LOBBY_READY, LOBBY_LEADER), their name. Texts are u8 their size
//        and their bytes.
//   'M'  a message in the lobby: u32 from whom, their name, the text
//   'P'  the prototypes, as World::State::WritePrototypes writes them: to
//        who joins, and to all again when tech upgrades have changed them
enum ServerMessage : uint8_t
{
    SERVER_LOBBY = 'L',
    SERVER_CHAT = 'M',
    SERVER_PROTOTYPES = 'P',
};

// The lobby's
enum LobbyFlags : uint8_t
{
    LOBBY_STARTED = 1,
    LOBBY_PAUSED = 2,
};

// Each member's
enum LobbyMemberFlags : uint8_t
{
    LOBBY_READY = 1,
    LOBBY_LEADER = 2,
};

// Who is in a network game, and what they play: the server's lobby, as its
// clients get it
struct Lobby
{
    struct Member
    {
        uint32_t Id = 0;
        std::string Name;
        uint8_t Faction = 0; // 0: watches
        bool Ready = false;
        bool Leader = false; // Starts the game
    };

    bool Started = false;
    bool Paused = false; // The game stands still: its leader stopped it
    int Level = 0;
    uint8_t Factions = 0;
    std::string LevelName;
    std::vector<Member> Members;

    std::string Write() const;
    bool Read(const uint8_t *data, size_t size);

    const Member *Find(uint32_t id) const;
};

// A network game's server (--host): it waits in the lobby, or runs the game
// and others play it at their machines. Whoever joins gets the lobby, and
// once the game runs, the level and the view, then every step
// (World::ViewStream), each client through a zlib stream of their own,
// flushed at each message, on the reliable channel. What clients ask for of
// the game comes as requests, which the game takes between steps.
class Server
{
public:
    struct Request
    {
        enum Type
        {
            JOIN,  // Owner the faction, 0 for none
            ORDER,  // Order
            LEFT,   // The client is gone
            REWIND,  // The game goes back a while, as its leader asked
            RESTART, // The level starts again, as its leader asked
        };

        Type RequestType = JOIN;
        uint32_t Client = 0;
        std::string Name;
        uint8_t Owner = 0;
        World::PlayerOrder Order;
    };

    Server();
    ~Server();

    // Opens the game on the port, its lobby of the level, whose factions
    // can be played. The one who sends the key starts it; without a key it
    // runs from the start. False when the port can't be opened.
    bool Open(uint16_t port, int level, const std::string &levelName, uint8_t factions, const std::string &leaderKey);

    // The game runs: everyone in the lobby plays the faction they chose,
    // as requests to join it, and those who come later join it watching
    void Start();

    // The one with the key asked to start the game
    bool StartAsked() const { return _startAsked; }

    // The one with the key stopped the game: it doesn't step until they let
    // it go on
    bool Paused() const { return _lobby.Paused; }

    // Whether the one with the key is, or was, there: once they've gone,
    // the game is over for everyone
    bool LeaderCame() const { return _leaderCame; }
    bool LeaderLeft() const { return _leaderLeft; }

    const Lobby &GetLobby() const { return _lobby; }

    // The fields of units' whole state, which those who play need to read
    // the unit they control (SendUnit): before the first step
    void SetUnitSchema(const World::State::Schema &schema) { _unitSchema = schema; }

    // After a step the recorder recorded: the step to the clients, and the
    // level and the view to those who came since
    void Step(int level, bool network, const std::string &levelDescription, const World::Recorder &recorder);

    // Between steps, while the recorder records the level: the level and
    // the view as its last step left it to those who came since, so that
    // they see the game while it stands still as well; to those whose
    // player changed, who they play as; and the view to everyone when it was
    // taken anew meanwhile, as when the game went back
    void Welcome(int level, bool network, const std::string &levelDescription, const World::Recorder &recorder);

    // After the step: to a client who plays, the unit they control
    void SendUnit(uint32_t client, const World::ControlledUnit &unit);

    // The prototypes as the game has them, to those who have the view and
    // haven't had them so: when tech upgrades changed them, and after views
    // went (ViewsSent), as to who joined or when the game went back
    void SendPrototypes(const std::string &protos);
    uint32_t ViewsSent() const { return _viewsSent; }

    // Between steps: takes in those who come and go, keeps in touch, and
    // tells everyone of the lobby when it changed
    void Service();

    // The game was left: tells everyone, and closes
    void Close();

    // What clients asked for of the game since the last time, in the order
    // it came
    std::vector<Request> TakeRequests();

    // A client plays as a player of the faction from the next step on (0:
    // only watches)
    void SetPlayer(uint32_t client, uint32_t player, uint8_t owner);

    // Before a step: a client's controls for it. They're taken one a step
    // in the order they were made, the last again until the next comes, so
    // that the game goes by the same controls step by step as the client's
    // machine did. False when none came lately.
    bool TakeControls(uint32_t client, World::PlayerControls &out);

    // The controls waiting go: they were made for what has been gone back
    // over
    void DropControls();

    // The level started again: everyone gets its view anew, whatever the
    // recorder's view they had
    void ViewAnew();

    bool IsOpen() const { return _session.IsOpen(); }
    size_t Clients() const { return _clients.size(); }

    // What was sent so far, to all of them, unpacked and as sent
    uint64_t BytesUnpacked() const { return _unpacked; }
    uint64_t BytesSent() const { return _sent; }

protected:
    struct Client
    {
        uint32_t Id = 0;
        std::string Name;
        std::unique_ptr<z_stream_s> Packer;
        bool HasLevel = false;
        bool HasView = false;
        uint32_t ViewEpoch = 0; // Of the recorder's view they have
        uint32_t Player = 0;    // Who they play as
        bool PlayerToSend = false;
        uint64_t ProtosHash = 0;   // Of the prototypes they have; 0 for none
        std::deque<World::PlayerControls> Controls; // Waiting to be taken
        World::PlayerControls Taken;                 // The last taken
        uint32_t ControlsNumber = 0; // The newest that came
        uint64_t ControlsTicks = 0;  // When (SDL_GetTicks); 0 for none yet
        size_t Waiting = 0;          // How many of their requests wait
        bool TooMany = false;        // More than may wait: said in the log
        bool Unreadable = false;     // Sent what can't be read: said in the log
    };

    void Poll();
    void Receive(const Event &event);
    void Ask(Client &client, const Request &request);
    bool SendView(Client &client, int level, bool network, const std::string &levelDescription,
                  const World::Recorder &recorder, std::string &image);
    void TellOver();
    void TellLobby();
    void TellLan();
    Client *Find(uint32_t id);
    Lobby::Member *FindMember(uint32_t id);
    void Send(Client &client, const std::string &msg);
    void Drop(uint32_t id);

    Session _session;
    std::vector<std::unique_ptr<Client>> _clients;
    std::vector<Request> _requests;
    World::State::Schema _unitSchema;
    uint64_t _unpacked = 0, _sent = 0;
    uint32_t _viewsSent = 0;

    Lobby _lobby;
    bool _lobbyChanged = false;
    std::string _leaderKey;
    bool _startAsked = false;
    bool _leaderCame = false;
    bool _leaderLeft = false;
};

}

#endif
