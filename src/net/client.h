#ifndef NET_CLIENT_H_INCLUDED
#define NET_CLIENT_H_INCLUDED

#include <cstdint>
#include <deque>
#include <memory>
#include <string>

#include "server.h"
#include "session.h"
#include "../world/playback.h"
#include "../world/viewstream.h"
#include "../world/playerorder.h"

struct z_stream_s;

namespace Net
{

// Playing or watching a network game at another machine, or in a server of
// this one (--join, and hosting): joined to the game's Server, it reads the
// lobby, and once the game runs, its view stream into frames for the replay
// viewer, keeping only the latest.
class Client : public World::FrameSource
{
public:
    struct Chat
    {
        uint32_t From = 0;
        std::string Name;
        std::string Text;
    };

    Client();
    ~Client();

    // Joins the game at the address as name, waiting up to timeoutMs for
    // the server to take them in. What comes after comes with Update.
    JoinResult Connect(const std::string &address, const std::string &name, uint32_t timeoutMs);

    // Who's there and what they play, once it came
    bool HasLobby() const { return _hasLobby; }
    const Lobby &GetLobby() const { return _lobby; }

    // The client as the server knows them, in the lobby
    uint32_t MyId() const { return _session.MyId(); }
    const std::string &MyName() const { return _session.MyName(); }

    // The lobby as it came has the client as the one who starts the game:
    // the server took their key
    bool Leads() const;

    // The lobby's messages that came since the last time
    std::vector<Chat> TakeChat();

    // In the lobby: the key of the one who starts the game, ready or not,
    // starting it (with the key), and a message to everyone
    void SendKey(const std::string &key);
    void SetReady(bool ready);
    void StartGame();
    void SendChat(const std::string &text);

    // The game's level and view came: it runs
    bool HasView() const { return _reader.HasView(); }

    int Level() const { return _reader.Level(); }
    bool NetworkLevel() const { return _reader.NetworkLevel(); }
    const std::string &LevelDescription() const { return _reader.LevelDescription(); }

    // The frames kept, the last one the latest step that came
    uint32_t FirstStep() const override;
    uint32_t LastStep() const override;

    // From the step it joined at to the latest
    int32_t Duration() const override;

    bool FrameAt(double step, World::Frame &out) override;
    bool Jumped() const override { return _jumped; }
    const World::Frame *StepFrame(uint32_t step) const override;

    bool Live() const override { return true; }
    bool Update() override;

    // The game was left, or can't be reached
    bool Ended() const { return _ended; }

    // Asks to play a faction (1-7) from now on, or only to watch (0); in
    // the lobby, the one to play once the game starts
    void JoinFaction(uint8_t owner) override;

    // The player they play as, once the game says so; 0 for none
    uint32_t Player() const override { return _reader.Player(); }

    // An order as that player
    void SendOrder(const World::PlayerOrder &order) override;

    // Their controls this step, numbered, which go on the latest-only
    // channel with the few before
    void SendControls(const World::PlayerControls &controls) override;

    // The unit they control as the game last told it, once
    bool TakeControlledUnit(World::ControlledUnit &out) override;

    // The prototypes as the game last sent them, once
    bool TakePrototypes(std::string &out) override;
    const World::State::Schema *UnitSchema() const override { return &_reader.UnitSchema(); }

    // The game stands still, as its host stopped it; the host is the one
    // who leads its lobby, who alone may stop it or let it go on
    bool Paused() const override { return _hasLobby && _lobby.Paused; }
    bool Hosts() const override { return Leads(); }
    void AskPause(bool paused) override;
    void AskRewind() override;
    void AskRestart() override;

    // What came so far, as it came and unpacked, and the steps
    uint64_t BytesReceived() const { return _received; }
    uint64_t BytesUnpacked() const { return _unpacked; }
    uint32_t StepsReceived() const { return _steps; }

    // A hash of the view after the latest step, to compare with the
    // game's: of every object's kind, id and bytes, in the order of their
    // keys (64-bit FNV-1a)
    uint64_t ViewHash() const;

    // Keeps the hash of the view after every step that's a multiple of
    // this many, from now on
    void KeepViewHashes(uint32_t every) { _hashEvery = every; }
    const std::vector<std::pair<uint32_t, uint64_t>> &ViewHashes() const { return _hashes; }

protected:
    typedef World::Frame Frame;

    // Unpacks and reads what came; false when it doesn't read
    bool Take(const std::vector<uint8_t> &packed);

    // To the server
    void SendToServer(const std::string &msg);

    Session _session;
    std::unique_ptr<z_stream_s> _unpacker;
    World::ViewStreamReader _reader;
    std::unique_ptr<World::FrameMaker> _maker;
    std::deque<Frame> _frames;
    uint32_t _joinStep = 0;
    bool _jumped = false;
    bool _jumpPending = false; // A new image came: the next frame drawn jumps
    bool _ended = false;
    uint64_t _received = 0, _unpacked = 0;
    uint32_t _steps = 0;
    std::deque<World::PlayerControls> _controlsSent; // The last few
    bool _unitFresh = false; // A unit came since it was taken
    std::string _protos;     // The prototypes that came, until taken
    uint32_t _hashEvery = 0;
    std::vector<std::pair<uint32_t, uint64_t>> _hashes;
    bool _hasLobby = false;
    Lobby _lobby;
    std::vector<Chat> _chat;
};

}

#endif
