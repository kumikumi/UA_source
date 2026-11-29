#include <algorithm>
#include <zlib.h>
#include <SDL3/SDL_timer.h>

#include "server.h"
#include "lan.h"
#include "../world/viewstream.h"
#include "../log.h"

namespace Net
{

// Clients at most: each gets the whole stream
constexpr uint32_t MAX_CLIENTS = 16;

// A client's controls wait no more than this many steps to be taken: more,
// as after a stall, and the oldest go, so that they don't lag behind
constexpr size_t MAX_CONTROLS_WAITING = 3;

// What a client asks for waits no more than this many requests to be taken,
// far more than a player's interface makes between two steps: the rest are
// dropped, as the game may stand still for as long as its player likes
constexpr size_t MAX_REQUESTS_WAITING = 1024;

// The last a client sent hold this long after it came: over a few lost on
// the way, but a client gone quiet doesn't drive on
constexpr uint64_t CONTROLS_HOLD_MS = 250;

// The longest name and lobby message passed on
constexpr size_t MAX_TEXT = 64;

static void PutText(std::string &out, const std::string &text)
{
    size_t size = std::min(text.size(), (size_t)255);
    out += (char)size;
    out.append(text, 0, size);
}

static bool GetText(const uint8_t *&data, const uint8_t *end, std::string &out)
{
    if ( data >= end || end - data < 1 + data[0] )
        return false;

    out.assign((const char *)data + 1, data[0]);
    data += 1 + data[0];
    return true;
}

std::string Lobby::Write() const
{
    std::string out(1, (char)SERVER_LOBBY);
    out += (char)((Started ? LOBBY_STARTED : 0) | (Paused ? LOBBY_PAUSED : 0));
    out += (char)(Level & 0xFF);
    out += (char)((Level >> 8) & 0xFF);
    out += (char)Factions;
    PutText(out, LevelName);
    out += (char)std::min(Members.size(), (size_t)255);

    for (size_t i = 0; i < Members.size() && i < 255; i++)
    {
        const Member &m = Members[i];

        for (int b = 0; b < 4; b++)
            out += (char)((m.Id >> (8 * b)) & 0xFF);

        out += (char)m.Faction;
        out += (char)((m.Ready ? LOBBY_READY : 0) | (m.Leader ? LOBBY_LEADER : 0));
        PutText(out, m.Name);
    }

    return out;
}

bool Lobby::Read(const uint8_t *data, size_t size)
{
    const uint8_t *end = data + size;

    if ( size < 6 || data[0] != SERVER_LOBBY )
        return false;

    Lobby lobby;
    lobby.Started = (data[1] & LOBBY_STARTED) != 0;
    lobby.Paused = (data[1] & LOBBY_PAUSED) != 0;
    lobby.Level = data[2] | (data[3] << 8);
    lobby.Factions = data[4];
    data += 5;

    if ( !GetText(data, end, lobby.LevelName) || data >= end )
        return false;

    size_t count = *data++;

    for (size_t i = 0; i < count; i++)
    {
        if ( end - data < 6 )
            return false;

        Member m;
        m.Id = data[0] | (data[1] << 8) | (data[2] << 16) | ((uint32_t)data[3] << 24);
        m.Faction = data[4];
        m.Ready = (data[5] & LOBBY_READY) != 0;
        m.Leader = (data[5] & LOBBY_LEADER) != 0;
        data += 6;

        if ( m.Faction > 7 || !GetText(data, end, m.Name) )
            return false;

        lobby.Members.push_back(m);
    }

    if ( data != end )
        return false;

    *this = lobby;
    return true;
}

const Lobby::Member *Lobby::Find(uint32_t id) const
{
    for ( const Member &m : Members )
    {
        if ( m.Id == id )
            return &m;
    }

    return NULL;
}

Server::Server() {}

Server::~Server()
{
    Close();
}

bool Server::Open(uint16_t port, int level, const std::string &levelName, uint8_t factions, const std::string &leaderKey)
{
    // The session counts the server among its players
    if ( !_session.Host("server", port, levelName, MAX_CLIENTS + 1, VERSION, true) )
    {
        ypa_log_out("Server: can't open port %d\n", (int)port);
        return false;
    }

    // Clients only talk to the server
    _session.SetRelaying(false);

    _lobby = Lobby();
    _lobby.Level = level;
    _lobby.LevelName = levelName;
    _lobby.Factions = factions;
    _lobby.Started = leaderKey.empty();
    _leaderKey = leaderKey;
    _startAsked = false;
    _leaderCame = false;
    _leaderLeft = false;

    TellLan();

    ypa_log_out("Server: open on port %d, level %d%s\n", (int)port, level, _lobby.Started ? "" : ", in the lobby");
    return true;
}

void Server::Start()
{
    if ( _lobby.Started )
        return;

    _lobby.Started = true;
    _lobbyChanged = true;

    for ( const Lobby::Member &m : _lobby.Members )
    {
        if ( !m.Faction )
            continue;

        Request join;
        join.RequestType = Request::JOIN;
        join.Client = m.Id;
        join.Name = m.Name;
        join.Owner = m.Faction;
        _requests.push_back(join);
    }

    ypa_log_out("Server: the game starts\n");
}

void Server::Drop(uint32_t id)
{
    for (auto it = _clients.begin(); it != _clients.end(); it++)
    {
        if ( (*it)->Id == id )
        {
            deflateEnd((*it)->Packer.get());
            _clients.erase(it);
            break;
        }
    }

    for (auto it = _lobby.Members.begin(); it != _lobby.Members.end(); it++)
    {
        if ( it->Id == id )
        {
            if ( it->Leader )
                _leaderLeft = true;

            _lobby.Members.erase(it);
            _lobbyChanged = true;
            break;
        }
    }
}

// The end of the stream to everyone
void Server::TellOver()
{
    std::string end = World::ViewStream::End();

    for ( std::unique_ptr<Client> &client : _clients )
        Send(*client, end);
}

// The lobby to everyone, when it changed
void Server::TellLobby()
{
    if ( !_lobbyChanged )
        return;

    std::string msg = _lobby.Write();

    for ( std::unique_ptr<Client> &client : _clients )
        Send(*client, msg);

    _lobbyChanged = false;
    TellLan();
}

// What those looking for games on the local network are told of this one:
// who leads its lobby, or this machine, its level, and who's in it
void Server::TellLan()
{
    LanGame game;
    game.Version = VERSION;
    game.Level = _lobby.Level;
    game.LevelName = _lobby.LevelName;
    game.Players = std::min(_lobby.Members.size(), (size_t)255);
    game.MaxPlayers = MAX_CLIENTS;
    game.Started = _lobby.Started;

    for ( const Lobby::Member &m : _lobby.Members )
    {
        if ( m.Leader )
            game.Name = m.Name;
    }

    if ( game.Name.empty() )
        game.Name = MachineName();

    _session.SetLanAnswer(game.Write());
}

void Server::Close()
{
    if ( !_session.IsOpen() )
        return;

    TellOver();
    _session.Flush();

    while ( !_clients.empty() )
        Drop(_clients.front()->Id);

    _session.Close();
    ypa_log_out("Server: closed, %llu bytes sent (%llu unpacked)\n", (unsigned long long)_sent, (unsigned long long)_unpacked);
}

void Server::Poll()
{
    Event event;

    while ( _session.Poll(&event) )
    {
        switch ( event.type )
        {
        case Event::PLAYER_JOINED:
        {
            std::unique_ptr<Client> client(new Client);
            client->Id = event.From;
            client->Name = event.Name.substr(0, MAX_TEXT);
            client->Packer.reset(new z_stream_s());

            if ( deflateInit(client->Packer.get(), 6) != Z_OK )
            {
                ypa_log_out("Server: no packer for %s\n", event.Name.c_str());
                break;
            }

            // In the lobby, a faction no one has chosen yet, if the level
            // has one left, else the first; once the game runs, they watch
            // until they choose
            Lobby::Member member;
            member.Id = client->Id;
            member.Name = client->Name;

            if ( !_lobby.Started )
            {
                uint8_t taken = 0;

                for ( const Lobby::Member &m : _lobby.Members )
                    taken |= 1 << m.Faction;

                for (int owner = 1; owner < 8 && !member.Faction; owner++)
                {
                    if ( (_lobby.Factions & (1 << owner)) && !(taken & (1 << owner)) )
                        member.Faction = owner;
                }

                for (int owner = 1; owner < 8 && !member.Faction; owner++)
                {
                    if ( _lobby.Factions & (1 << owner) )
                        member.Faction = owner;
                }
            }

            ypa_log_out("Server: %s joined\n", event.Name.c_str());
            _clients.push_back(std::move(client));
            _lobby.Members.push_back(member);
            _lobbyChanged = true;
            break;
        }

        case Event::PLAYER_LEFT:
        {
            ypa_log_out("Server: %s left\n", event.Name.c_str());

            Request left;
            left.RequestType = Request::LEFT;
            left.Client = event.From;
            left.Name = event.Name;
            _requests.push_back(left);

            Drop(event.From);
            break;
        }

        case Event::DATA:
            Receive(event);
            break;

        default:
            break;
        }
    }
}

Server::Client *Server::Find(uint32_t id)
{
    for ( std::unique_ptr<Client> &client : _clients )
    {
        if ( client->Id == id )
            return client.get();
    }

    return NULL;
}

Lobby::Member *Server::FindMember(uint32_t id)
{
    for ( Lobby::Member &m : _lobby.Members )
    {
        if ( m.Id == id )
            return &m;
    }

    return NULL;
}

void Server::Receive(const Event &event)
{
    Client *client = Find(event.From);
    Lobby::Member *member = FindMember(event.From);

    if ( !client || !member || event.Data.empty() )
        return;

    Request request;
    request.Client = event.From;
    request.Name = client->Name;

    const uint8_t *data = event.Data.data();
    size_t size = event.Data.size();

    switch ( data[0] )
    {
    case CLIENT_KEY:
        if ( _leaderKey.empty() || std::string((const char *)data + 1, size - 1) != _leaderKey )
            break;

        if ( !member->Leader )
            ypa_log_out("Server: %s starts the game\n", client->Name.c_str());

        member->Leader = true;
        member->Ready = true;
        _leaderCame = true;
        _lobbyChanged = true;
        return;

    case CLIENT_JOIN:
        if ( size != 2 || data[1] > 7 )
            break;

        // In the lobby, what they'll play; in the game, what they play
        // once the game has taken it in (SetPlayer)
        if ( !_lobby.Started )
        {
            member->Faction = (_lobby.Factions & (1 << data[1])) ? data[1] : 0;
            _lobbyChanged = true;
            return;
        }

        request.RequestType = Request::JOIN;
        request.Owner = data[1];
        Ask(*client, request);
        return;

    case CLIENT_READY:
        if ( size != 2 )
            break;

        member->Ready = data[1] != 0 || member->Leader;
        _lobbyChanged = true;
        return;

    case CLIENT_PAUSE:
        if ( size != 2 )
            break;

        if ( member->Leader && _lobby.Started && _lobby.Paused != (data[1] != 0) )
        {
            _lobby.Paused = data[1] != 0;
            _lobbyChanged = true;
            ypa_log_out("Server: %s %s\n", client->Name.c_str(), _lobby.Paused ? "stops the game" : "lets the game go on");
        }
        return;

    case CLIENT_REWIND:
        if ( size != 1 )
            break;

        if ( member->Leader && _lobby.Started )
        {
            ypa_log_out("Server: %s takes the game back\n", client->Name.c_str());
            request.RequestType = Request::REWIND;
            _requests.push_back(request);
        }
        return;

    case CLIENT_RESTART:
        if ( size != 1 )
            break;

        if ( member->Leader && _lobby.Started )
        {
            ypa_log_out("Server: %s starts the level again\n", client->Name.c_str());
            request.RequestType = Request::RESTART;
            _requests.push_back(request);
        }
        return;

    case CLIENT_START:
        if ( size != 1 )
            break;

        if ( member->Leader && !_lobby.Started )
            _startAsked = true;
        return;

    case CLIENT_CHAT:
    {
        std::string text((const char *)data + 1, std::min(size - 1, MAX_TEXT));

        std::string msg(1, (char)SERVER_CHAT);

        for (int b = 0; b < 4; b++)
            msg += (char)((client->Id >> (8 * b)) & 0xFF);

        PutText(msg, client->Name);
        PutText(msg, text);

        for ( std::unique_ptr<Client> &c : _clients )
            Send(*c, msg);
        return;
    }

    case CLIENT_ORDER:
        if ( !request.Order.Read(data + 1, size - 1) )
            break;

        request.RequestType = Request::ORDER;
        Ask(*client, request);
        return;

    case CLIENT_CONTROLS:
    {
        // The last few made, the newest last: those not taken in yet wait
        // their turn
        size_t count = size >= 2 ? data[1] : 0;
        size_t each = (size - 2) / std::max(count, (size_t)1);

        if ( !count || size != 2 + count * each )
            break;

        std::vector<World::PlayerControls> controls(count);
        bool read = true;

        for (size_t i = 0; i < count && read; i++)
            read = controls[i].Read(data + 2 + i * each, each);

        if ( !read )
            break;

        for ( const World::PlayerControls &c : controls )
        {
            if ( client->ControlsTicks && c.Number <= client->ControlsNumber )
                continue;

            client->Controls.push_back(c);
            client->ControlsNumber = c.Number;
        }

        // Whether or not anyone takes them
        while ( client->Controls.size() > MAX_CONTROLS_WAITING )
            client->Controls.pop_front();

        client->ControlsTicks = SDL_GetTicks();
        return;
    }

    default:
        break;
    }

    // Said once: a client can send it again and again
    if ( !client->Unreadable )
        ypa_log_out("Server: %s sent what can't be read (%d bytes)\n", client->Name.c_str(), (int)size);

    client->Unreadable = true;
}

// What a client asks for, to wait until the game takes it
void Server::Ask(Client &client, const Request &request)
{
    if ( client.Waiting >= MAX_REQUESTS_WAITING )
    {
        if ( !client.TooMany )
            ypa_log_out("Server: %s asks for more than the game takes, the rest is dropped\n", client.Name.c_str());

        client.TooMany = true;
        return;
    }

    client.Waiting++;
    _requests.push_back(request);
}

std::vector<Server::Request> Server::TakeRequests()
{
    std::vector<Request> taken;
    taken.swap(_requests);

    for ( std::unique_ptr<Client> &client : _clients )
        client->Waiting = 0;

    return taken;
}

void Server::SetPlayer(uint32_t client, uint32_t player, uint8_t owner)
{
    if ( Client *c = Find(client) )
    {
        // Playing as another, or no longer, the controls they made for
        // the unit they controlled are done with. They're numbered on, for
        // as long as the client is connected (Net::Client).
        if ( c->Player != player )
        {
            c->Controls.clear();
            c->Taken = World::PlayerControls();
        }

        c->Player = player;
        c->PlayerToSend = true;
    }

    if ( Lobby::Member *m = FindMember(client) )
    {
        uint8_t faction = player ? owner : 0;

        if ( m->Faction != faction )
            _lobbyChanged = true;

        m->Faction = faction;
    }
}

void Server::ViewAnew()
{
    for ( std::unique_ptr<Client> &client : _clients )
        client->HasView = false;
}

void Server::DropControls()
{
    for ( std::unique_ptr<Client> &client : _clients )
        client->Controls.clear();
}

bool Server::TakeControls(uint32_t client, World::PlayerControls &out)
{
    Client *c = Find(client);

    if ( !c || !c->ControlsTicks )
        return false;

    if ( !c->Controls.empty() )
    {
        c->Taken = c->Controls.front();
        c->Controls.pop_front();
    }
    else if ( SDL_GetTicks() - c->ControlsTicks > CONTROLS_HOLD_MS )
    {
        return false;
    }

    out = c->Taken;
    return true;
}

void Server::SendUnit(uint32_t client, const World::ControlledUnit &unit)
{
    Client *c = Find(client);

    if ( c && c->HasView )
        Send(*c, World::ViewStream::Unit(unit));
}

// 64-bit FNV-1a
static uint64_t Hash(const std::string &data)
{
    uint64_t hash = 14695981039346656037ull;

    for ( unsigned char c : data )
    {
        hash ^= c;
        hash *= 1099511628211ull;
    }

    return hash;
}

void Server::SendPrototypes(const std::string &protos)
{
    uint64_t hash = Hash(protos);
    std::string msg;

    for ( std::unique_ptr<Client> &client : _clients )
    {
        if ( !client->HasView || client->ProtosHash == hash )
            continue;

        if ( msg.empty() )
            msg = std::string(1, (char)SERVER_PROTOTYPES) + protos;

        Send(*client, msg);
        client->ProtosHash = hash;
    }
}

void Server::Service()
{
    if ( !_session.IsOpen() )
        return;

    Poll();
    TellLobby();
    _session.Flush();
}

// Packs a message on the client's stream and sends it whole
void Server::Send(Client &client, const std::string &msg)
{
    z_stream_s *z = client.Packer.get();
    std::string packed;
    unsigned char buf[16384];

    z->next_in = (Bytef *)msg.data();
    z->avail_in = msg.size();

    do
    {
        z->next_out = buf;
        z->avail_out = sizeof(buf);
        deflate(z, Z_SYNC_FLUSH);
        packed.append((const char *)buf, sizeof(buf) - z->avail_out);
    }
    while ( z->avail_out == 0 );

    _session.Send(client.Id, packed.data(), packed.size(), RELIABLE);
    _unpacked += msg.size();
    _sent += packed.size();
}

// To a client, what they lack to read the steps that come: the level, who
// they play as, and the view as the recorder has it, after its last step,
// when they have none or it was taken anew. True when the view went; image
// is its message, made once for all who get it.
bool Server::SendView(Client &client, int level, bool network, const std::string &levelDescription,
                      const World::Recorder &recorder, std::string &image)
{
    if ( !client.HasLevel )
    {
        Send(client, World::ViewStream::Hello(level, network, levelDescription, recorder.ViewSchema(), _unitSchema));
        client.HasLevel = true;
    }

    // Who they play as since this step
    if ( client.PlayerToSend )
    {
        Send(client, World::ViewStream::You(client.Player));
        client.PlayerToSend = false;
    }

    if ( client.HasView && client.ViewEpoch == recorder.ViewEpoch() )
        return false;

    if ( image.empty() )
        image = World::ViewStream::Image(recorder);

    Send(client, image);
    client.HasView = true;
    client.ViewEpoch = recorder.ViewEpoch();
    _viewsSent++;
    return true;
}

void Server::Step(int level, bool network, const std::string &levelDescription, const World::Recorder &recorder)
{
    if ( !_session.IsOpen() )
        return;

    Poll();
    TellLobby();

    std::string step, image;

    for ( std::unique_ptr<Client> &client : _clients )
    {
        // The view after this step, to read the next ones from: to those
        // who just came, and to everyone when it was taken anew
        if ( SendView(*client, level, network, levelDescription, recorder, image) )
            continue;

        if ( step.empty() )
            step = World::ViewStream::Step(recorder);

        Send(*client, step);
    }

    _session.Flush();
}

void Server::Welcome(int level, bool network, const std::string &levelDescription, const World::Recorder &recorder)
{
    if ( !_session.IsOpen() )
        return;

    std::string image;
    bool sent = false;

    // Those who have the view get on with the next step; who they play as,
    // when that changed, and the view, when it was taken anew while the
    // game stood still, they're told at once
    for ( std::unique_ptr<Client> &client : _clients )
    {
        if ( client->HasView && client->ViewEpoch == recorder.ViewEpoch() && !client->PlayerToSend )
            continue;

        SendView(*client, level, network, levelDescription, recorder, image);
        sent = true;
    }

    if ( sent )
        _session.Flush();
}

}
