#include <algorithm>
#include <zlib.h>
#include <SDL3/SDL_timer.h>

#include "viewserver.h"
#include "../world/viewstream.h"
#include "../log.h"

namespace Net
{

// Watchers at most: each gets the whole stream
constexpr uint32_t MAX_WATCHERS = 16;

// A watcher's controls wait no more than this many steps to be taken: more,
// as after a stall, and the oldest go, so that they don't lag behind
constexpr size_t MAX_CONTROLS_WAITING = 3;

// What a watcher asks for waits no more than this many requests to be taken,
// far more than a player's interface makes between two steps: the rest are
// dropped, as the game may stand still for as long as its player likes
constexpr size_t MAX_REQUESTS_WAITING = 1024;

// The last a watcher sent hold this long after it came: over a few lost on
// the way, but a watcher gone quiet doesn't drive on
constexpr uint64_t CONTROLS_HOLD_MS = 250;

ViewServer::ViewServer() {}

ViewServer::~ViewServer()
{
    Close();
}

bool ViewServer::Open(uint16_t port, const std::string &name)
{
    // The session counts the game among its players
    if ( !_session.Host(name, port, name, MAX_WATCHERS + 1, VIEW_VERSION, true) )
    {
        ypa_log_out("Watching: can't open port %d\n", (int)port);
        return false;
    }

    // Watchers only talk to the game
    _session.SetRelaying(false);

    ypa_log_out("Watching: open on port %d\n", (int)port);
    return true;
}

void ViewServer::Drop(uint32_t id)
{
    for (auto it = _watchers.begin(); it != _watchers.end(); it++)
    {
        if ( (*it)->Id == id )
        {
            deflateEnd((*it)->Packer.get());
            _watchers.erase(it);
            return;
        }
    }
}

// The end of the stream to those who haven't been sent it
void ViewServer::TellOver()
{
    std::string end = World::ViewStream::End();

    for ( std::unique_ptr<Watcher> &watcher : _watchers )
    {
        if ( !watcher->ToldOver )
            Send(*watcher, end);

        watcher->ToldOver = true;
    }
}

void ViewServer::LevelOver()
{
    if ( !_session.IsOpen() )
        return;

    _levelOver = true;
    TellOver();
    _session.Flush();
}

void ViewServer::Close()
{
    if ( !_session.IsOpen() )
        return;

    TellOver();
    _session.Flush();

    while ( !_watchers.empty() )
        Drop(_watchers.front()->Id);

    _session.Close();
    ypa_log_out("Watching: closed, %llu bytes sent (%llu unpacked)\n", (unsigned long long)_sent, (unsigned long long)_unpacked);
}

void ViewServer::Poll()
{
    Event event;

    while ( _session.Poll(&event) )
    {
        switch ( event.type )
        {
        case Event::PLAYER_JOINED:
        {
            std::unique_ptr<Watcher> watcher(new Watcher);
            watcher->Id = event.From;
            watcher->Name = event.Name;
            watcher->Packer.reset(new z_stream_s());

            if ( deflateInit(watcher->Packer.get(), 6) != Z_OK )
            {
                ypa_log_out("Watching: no packer for %s\n", event.Name.c_str());
                break;
            }

            ypa_log_out("Watching: %s joined\n", event.Name.c_str());
            _watchers.push_back(std::move(watcher));
            break;
        }

        case Event::PLAYER_LEFT:
        {
            ypa_log_out("Watching: %s left\n", event.Name.c_str());

            Request left;
            left.RequestType = Request::LEFT;
            left.Watcher = event.From;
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

ViewServer::Watcher *ViewServer::Find(uint32_t id)
{
    for ( std::unique_ptr<Watcher> &watcher : _watchers )
    {
        if ( watcher->Id == id )
            return watcher.get();
    }

    return NULL;
}

void ViewServer::Receive(const Event &event)
{
    Watcher *watcher = Find(event.From);

    if ( !watcher || event.Data.empty() )
        return;

    Request request;
    request.Watcher = event.From;
    request.Name = event.Name;

    const uint8_t *data = event.Data.data();
    size_t size = event.Data.size();

    switch ( data[0] )
    {
    case WATCHER_JOIN:
        if ( size != 2 || data[1] > 7 )
            break;

        request.RequestType = Request::JOIN;
        request.Owner = data[1];
        Ask(*watcher, request);
        return;

    case WATCHER_ORDER:
        if ( !request.Order.Read(data + 1, size - 1) )
            break;

        request.RequestType = Request::ORDER;
        Ask(*watcher, request);
        return;

    case WATCHER_CONTROLS:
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
            if ( watcher->ControlsTicks && c.Number <= watcher->ControlsNumber )
                continue;

            watcher->Controls.push_back(c);
            watcher->ControlsNumber = c.Number;
        }

        // Whether or not anyone takes them
        while ( watcher->Controls.size() > MAX_CONTROLS_WAITING )
            watcher->Controls.pop_front();

        watcher->ControlsTicks = SDL_GetTicks();
        return;
    }

    default:
        break;
    }

    // Said once: a watcher can send it again and again
    if ( !watcher->Unreadable )
        ypa_log_out("Watching: %s sent what can't be read (%d bytes)\n", event.Name.c_str(), (int)size);

    watcher->Unreadable = true;
}

// What a watcher asks for, to wait until the game takes it
void ViewServer::Ask(Watcher &watcher, const Request &request)
{
    if ( watcher.Waiting >= MAX_REQUESTS_WAITING )
    {
        if ( !watcher.TooMany )
            ypa_log_out("Watching: %s asks for more than the game takes, the rest is dropped\n", watcher.Name.c_str());

        watcher.TooMany = true;
        return;
    }

    watcher.Waiting++;
    _requests.push_back(request);
}

std::vector<ViewServer::Request> ViewServer::TakeRequests()
{
    std::vector<Request> taken;
    taken.swap(_requests);

    for ( std::unique_ptr<Watcher> &watcher : _watchers )
        watcher->Waiting = 0;

    return taken;
}

void ViewServer::SetPlayer(uint32_t watcher, uint32_t player)
{
    if ( Watcher *w = Find(watcher) )
    {
        // Playing as another, or no longer, the controls they made for
        // the unit they controlled are done with. They're numbered on, for
        // as long as the watcher is connected (ViewClient).
        if ( w->Player != player )
        {
            w->Controls.clear();
            w->Taken = World::PlayerControls();
        }

        w->Player = player;
        w->PlayerToSend = true;
    }
}

bool ViewServer::TakeControls(uint32_t watcher, World::PlayerControls &out)
{
    Watcher *w = Find(watcher);

    if ( !w || !w->ControlsTicks )
        return false;

    if ( !w->Controls.empty() )
    {
        w->Taken = w->Controls.front();
        w->Controls.pop_front();
    }
    else if ( SDL_GetTicks() - w->ControlsTicks > CONTROLS_HOLD_MS )
    {
        return false;
    }

    out = w->Taken;
    return true;
}

void ViewServer::SendUnit(uint32_t watcher, const World::ControlledUnit &unit)
{
    Watcher *w = Find(watcher);

    if ( w && w->HasView && !w->ToldOver )
        Send(*w, World::ViewStream::Unit(unit));
}

void ViewServer::Service()
{
    if ( !_session.IsOpen() )
        return;

    Poll();

    // Those who come when the level is over are told so at once
    if ( _levelOver )
        TellOver();

    _session.Flush();
}

// Packs a message on the watcher's stream and sends it whole
void ViewServer::Send(Watcher &watcher, const std::string &msg)
{
    z_stream_s *z = watcher.Packer.get();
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

    _session.Send(watcher.Id, packed.data(), packed.size(), RELIABLE);
    _unpacked += msg.size();
    _sent += packed.size();
}

// To a watcher, what they lack to read the steps that come: the level, who
// they play as, and the view as the recorder has it, after its last step,
// when they have none or it was taken anew. True when the view went; image
// is its message, made once for all who get it.
bool ViewServer::SendView(Watcher &watcher, int level, const std::string &levelDescription, const World::Recorder &recorder,
                          std::string &image)
{
    if ( !watcher.HasLevel )
    {
        Send(watcher, World::ViewStream::Hello(level, levelDescription, recorder.ViewSchema(), _unitSchema));
        watcher.HasLevel = true;
    }

    // Who they play as since this step
    if ( watcher.PlayerToSend )
    {
        Send(watcher, World::ViewStream::You(watcher.Player));
        watcher.PlayerToSend = false;
    }

    if ( watcher.HasView && watcher.ViewEpoch == recorder.ViewEpoch() )
        return false;

    if ( image.empty() )
        image = World::ViewStream::Image(recorder);

    Send(watcher, image);
    watcher.HasView = true;
    watcher.ViewEpoch = recorder.ViewEpoch();
    return true;
}

void ViewServer::Step(int level, const std::string &levelDescription, const World::Recorder &recorder)
{
    if ( !_session.IsOpen() )
        return;

    Poll();

    std::string step, image;
    _levelOver = false;

    for ( std::unique_ptr<Watcher> &watcher : _watchers )
    {
        // Their stream ended with the level before
        if ( watcher->ToldOver )
            continue;

        // The view after this step, to read the next ones from: to those
        // who just came, and to everyone when it was taken anew
        if ( SendView(*watcher, level, levelDescription, recorder, image) )
            continue;

        if ( step.empty() )
            step = World::ViewStream::Step(recorder);

        Send(*watcher, step);
    }

    _session.Flush();
}

void ViewServer::Welcome(int level, const std::string &levelDescription, const World::Recorder &recorder)
{
    if ( !_session.IsOpen() )
        return;

    std::string image;
    bool sent = false;
    _levelOver = false;

    // Those who have the view get on with the next step
    for ( std::unique_ptr<Watcher> &watcher : _watchers )
    {
        if ( !watcher->HasView && !watcher->ToldOver )
            sent |= SendView(*watcher, level, levelDescription, recorder, image);
    }

    if ( sent )
        _session.Flush();
}

}
