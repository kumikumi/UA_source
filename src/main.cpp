#define GLOBAL
// Gives Windows GUI programs their WinMain entry point, as SDL2main did.
#include <SDL3/SDL_main.h>
#include <cstdio>
#include <cstdlib>
#include <map>
#if defined(_WIN32)
#include <process.h>
#else
#include <unistd.h>
#endif
#include "system/fsmgr.h"
#include "system/system.h"
#include "env.h"

#include "includes.h"
#include "system/gfx.h"
#include "system/inpt.h"
#include "system/perf.h"
#include "winp.h"
#include "wintimer.h"

#include "ade.h"
#include "area.h"
#include "amesh.h"
#include "bitmap.h"
#include "bmpAnm.h"
#include "base.h"
#include "ilbm.h"
#include "particle.h"
#include "embed.h"
#include "ypabact.h"
#include "ypatank.h"
#include "ypacar.h"
#include "ypaflyer.h"
#include "yparobo.h"
#include "ypaufo.h"
#include "3ds.h"
#include "image.h"


#include "font.h"
#include "yw.h"
#include "benchmark.h"

#include "button.h"



#include "system/movie.h"
#include "system/inivals.h"
#include "system/cmdline.h"
#include "net/server.h"
#include "net/client.h"
#include "net/serverprocess.h"
#include "obj3d.h"


int tmpSettingsSaved = 0;
std::string buildDate;

// Where a level started from the command line is recorded when --record
// doesn't say, once it is (TemporaryRecordingPath)
static std::string temporaryRecording;

int tform_inited = 0;
int audio_inited = 0;
int input_inited = 0;

enum GAME_SCREEN_MODE {
    GAME_SCREEN_MODE_UNKNOWN = 0,
    GAME_SCREEN_MODE_MENU = 1,
    GAME_SCREEN_MODE_GAME = 2,
    GAME_SCREEN_MODE_REPLAY = 3 // The replay viewer
};

GAME_SCREEN_MODE GameScreenMode;
UserData userdata;

static Benchmark benchmark; // --bench

// --headless: nothing shown, heard or read from the controls, and the
// level run as fast as the machine can. --time-limit in timer ticks, 0 for
// none.
static bool headless = false;
static bool aiOnly = false; // --ai-only
static int32_t headlessTimeLimit = 0;

// --list-levels: the levels the command line takes listed, and nothing
// started
static bool listLevels = false;

static std::string recordFile; // --record
static bool recordFull = false; // --record-full
static uint32_t checkResumeStep = 0; // --check-resume

// --host --headless: the server of a network game, which runs the level for
// those who join it (Net::Server); servedStep is the recorder's last step
// sent
static Net::Server server;
static uint32_t servedStep = 0;

// The prototypes' changes and the views sent, as when the prototypes were
// last served
static uint32_t servedProtosChanges = UINT32_MAX;
static uint32_t servedViews = UINT32_MAX;

// The prototypes as tech upgrades have changed them, to those who haven't
// had them so: when they changed, and to those who just got the view, as
// they came, or the game went back or started again. Not looked into
// otherwise: making them takes as long as a few steps.
static void ServePrototypes()
{
    if ( !server.IsOpen() || !ypaworld->_recorder.IsRecording() ||
         (ypaworld->_protosChanges == servedProtosChanges && server.ViewsSent() == servedViews) )
        return;

    servedProtosChanges = ypaworld->_protosChanges;
    servedViews = server.ViewsSent();
    server.SendPrototypes(World::State::WritePrototypes(ypaworld));
}

// Those who play at their machines: the player each client plays as, as
// whom and which faction, their controls this step, the number of the last
// of their controls the game went by (0 for none yet), and whether the log
// says that they order more than the game takes
struct RemotePlayer
{
    uint32_t Player = 0;
    std::string Name;
    uint8_t Owner = 0;
    TInputState Input;
    uint32_t Controls = 0;
    bool TooManyOrders = false;
};

static std::map<uint32_t, RemotePlayer> remotePlayers; // By client

// The level's players as the clients play them. After the level was started
// again or restored (rewound, loaded), those it has whom no client plays go,
// their factions back to the AI if no one else plays them, and the clients
// who play and whom it doesn't have join their faction anew as the same
// players: their machines play on as they did.
static void MatchClientsPlayers()
{
    std::vector<World::Player *> unplayed;

    for ( const std::unique_ptr<World::Player> &player : ypaworld->_players )
    {
        if ( player.get() == ypaworld->LocalPlayer() )
            continue;

        bool played = false;

        for ( const auto &it : remotePlayers )
        {
            if ( it.second.Player == player->Id && it.second.Owner == player->Owner )
                played = true;
        }

        if ( !played )
            unplayed.push_back(player.get());
    }

    for ( World::Player *player : unplayed )
    {
        ypa_log_out("Server: no one plays player %u of faction %d any more\n", player->Id, (int)player->Owner);
        ypaworld->RemovePlayer(player);
    }

    for ( auto it = remotePlayers.begin(); it != remotePlayers.end(); )
    {
        if ( ypaworld->FindPlayer(it->second.Player) )
        {
            it++;
            continue;
        }

        World::Player *player = ypaworld->AddFactionPlayer(it->second.Name, it->second.Owner, it->second.Player);
        server.SetPlayer(it->first, player ? player->Id : 0, it->second.Owner);

        if ( player )
        {
            ypa_log_out("Server: %s plays faction %d again as player %u\n", it->second.Name.c_str(), (int)it->second.Owner, player->Id);
            it->second.Player = player->Id;
            it++;
        }
        else
        {
            ypa_log_out("Server: %s can't play faction %d again, which has no units\n", it->second.Name.c_str(), (int)it->second.Owner);
            it = remotePlayers.erase(it);
        }
    }
}

static bool StartDirectLevel();
static int StartCustomLevel(bool fromMenus);

// What everyone's told with the next step, of what the host did in the last:
// they got that step as its view anew, without its messages
static std::string hostNotice;

// The host asked to take the game back, before the step, or to start the
// level again, after it
static bool rewindAsked = false;
static bool restartAsked = false;

// Before a step, and while the host has stopped the game: what the clients
// asked for since the last time. A client who joins a faction becomes a new
// player of it, who goes when they join another, only watch again or leave:
// at once, stood still or not. What the host asks of the game is done before
// the step, or after it, or at once when it stands still.
static void TakeClientsRequests()
{
    if ( !hostNotice.empty() )
    {
        TInfoMessage msg;
        msg.Owner = 0;
        msg.unit = NULL;
        msg.Priority = 10;
        msg.MsgID = 0;
        msg.txt = hostNotice;
        ypaworld->ShowMessage(&msg);
        hostNotice.clear();
    }

    MatchClientsPlayers();

    if ( !server.IsOpen() )
        return;

    for ( const Net::Server::Request &request : server.TakeRequests() )
    {
        auto it = remotePlayers.find(request.Client);
        World::Player *player = it != remotePlayers.end() ? ypaworld->FindPlayer(it->second.Player) : NULL;

        switch ( request.RequestType )
        {
        case Net::Server::Request::JOIN:
        case Net::Server::Request::LEFT:
            if ( player )
            {
                ypa_log_out("Server: %s no longer plays faction %d\n", request.Name.c_str(), (int)player->Owner);
                ypaworld->RemovePlayer(player);
                player = NULL;
            }

            if ( it != remotePlayers.end() )
                remotePlayers.erase(it);

            if ( request.RequestType == Net::Server::Request::LEFT )
                break;

            if ( request.Owner )
            {
                player = ypaworld->AddFactionPlayer(request.Name, request.Owner);

                if ( player )
                {
                    RemotePlayer &remote = remotePlayers[request.Client];
                    remote.Player = player->Id;
                    remote.Name = request.Name;
                    remote.Owner = request.Owner;
                    ypa_log_out("Server: %s plays faction %d as player %u\n", request.Name.c_str(), (int)request.Owner, player->Id);
                }
                else
                {
                    ypa_log_out("Server: %s can't play faction %d, which has no units\n", request.Name.c_str(), (int)request.Owner);
                }
            }

            server.SetPlayer(request.Client, player ? player->Id : 0, request.Owner);
            break;

        case Net::Server::Request::ORDER:
            if ( !player )
                break;

            // The game carries out one command a step: those that come
            // faster for long are dropped
            if ( player->Pending.size() < World::Player::MaxPending )
            {
                player->Pending.push_back(request.Order);
            }
            else if ( !it->second.TooManyOrders )
            {
                ypa_log_out("Server: %s orders more than the game carries out, the rest is dropped\n", request.Name.c_str());
                it->second.TooManyOrders = true;
            }
            break;

        case Net::Server::Request::REWIND:
            rewindAsked = true;
            break;

        case Net::Server::Request::RESTART:
            restartAsked = true;
            break;
        }
    }

}

// Before a step, or while it stands still, as the host asked: the level as it
// was a while back, played by those who play now, the controls they made
// since gone. Everyone gets the view anew, with the step or at once.
static void TakeGameBackIfAsked()
{
    if ( rewindAsked && !restartAsked && ypaworld->RewindLevel() )
    {
        // The recorder's steps go on from lower: none of them is served yet
        servedStep = UINT32_MAX;
        MatchClientsPlayers();
        server.DropControls();
        hostNotice = Locale::Text::Feedback(Locale::FEEDBACK_REWOUND);
    }

    rewindAsked = false;
}

// Before a step: the controls each client who plays made for it
static void TakeClientsControls()
{
    for ( auto &it : remotePlayers )
    {
        if ( World::Player *player = ypaworld->FindPlayer(it.second.Player) )
        {
            it.second.Input = TInputState();
            it.second.Input.Period = World::CVStepTicks;

            // With none come, the last the game went by stays the last: the
            // state has those up to it
            World::PlayerControls controls;

            if ( server.TakeControls(it.first, controls) )
            {
                controls.To(it.second.Input);
                it.second.Controls = controls.Number;
            }

            player->Input = &it.second.Input;
        }
    }
}

// After a step: what it changed to the clients
static void ServeStep()
{
    if ( !server.IsOpen() || ypaworld->_recorder.Step() == servedStep || !ypaworld->_recorder.IsRecording() )
        return;

    servedStep = ypaworld->_recorder.Step();
    server.Step(ypaworld->_level, ypaworld->_recorder);

    ServePrototypes();

    // To each client who plays, the unit they drive as the step left it,
    // all of it, and the controls it went by: their machine drives it on
    // from there
    for ( const auto &it : remotePlayers )
    {
        World::Player *player = ypaworld->FindPlayer(it.second.Player);
        NC_STACK_ypabact *driven = player ? player->Driven() : NULL;

        if ( !driven )
            continue;

        World::State::Visitor v(World::State::Visitor::WRITE, ypaworld, World::State::PART_ALL);
        driven->VisitState(v);

        World::ControlledUnit unit;
        unit.Step = servedStep;
        unit.Time = v.Time();
        unit.Controls = it.second.Controls;
        unit.Kind = World::State::KIND_UNIT + driven->_bact_type;
        unit.Id = driven->_gid;
        unit.Fields = std::move(v.Out());

        server.SendUnit(it.first, unit);
    }
}

// Between steps: clients come and go, and those who came get the level and
// the view at once, not with the next step
static void ServeClients()
{
    server.Service();

    if ( server.IsOpen() && ypaworld->_recorder.IsRecording() )
    {
        server.Welcome(ypaworld->_level, ypaworld->_recorder);
        ServePrototypes();
    }
}

// The level the command line starts the game in: --level, --load or the
// benchmark's, or the replay it shows (--replay). Nothing of it is written to the player's profile.
struct DirectStart
{
    std::string Level;    // Started as new, by its identifier
    World::Level Setup;   // As CheckDirectStart finds it
    bool Watched = false; // No one plays it: it names no faction to play
    std::string SaveFile; // Or from this saved game or recording
    bool HasStep = false; // --step: from after this step of the recording
    uint32_t Step = 0;
    std::string ReplayFile; // --replay: this recording in the replay viewer
};

static DirectStart directStart;

// The network game the command line hosts or joins (--host, --join): in a
// window, through the menus' lobby, which the game leaves at once when it
// runs; --headless, the server or a client that shows nothing
struct NetStart
{
    std::string HostLevel; // Its identifier
    std::string JoinAddress;
    std::string Callsign;
    int Faction = 0;                    // --faction, 0 to watch
    uint16_t Port = Net::DEFAULT_PORT; // --port
    std::string LobbyKey;              // --lobby

    bool Active() const { return !HostLevel.empty() || !JoinAddress.empty(); }
    bool Server() const { return !HostLevel.empty() && headless; }
};

static NetStart netStart;

// At most this many steps per frame. A machine that cannot keep up makes the
// game run slower, instead of frames growing longer as they catch up.
static const int32_t SimMaxStepsPerFrame = 4;

static int32_t simPendingTicks = 0;   // Time not simulated yet
static TInputState lastStepInput;      // Input of the last simulation step

// Drops the one-time events of an input state, leaving what is held down.
static void ClearInputEvents(TInputState *inpt)
{
    inpt->KbdLastHit = Input::KC_NONE;
    inpt->HotKeyID = -1;
    inpt->chr = 0;
    inpt->ClickInf.flag &= ~(TClickBoxInf::FLAG_LM_DOWN | TClickBoxInf::FLAG_LM_UP |
                             TClickBoxInf::FLAG_RM_DOWN | TClickBoxInf::FLAG_RM_UP |
                             TClickBoxInf::FLAG_MM_DOWN | TClickBoxInf::FLAG_MM_UP |
                             TClickBoxInf::FLAG_BTN_DOWN | TClickBoxInf::FLAG_BTN_UP |
                             TClickBoxInf::FLAG_DBL_CLICK);
}

// Runs the simulation steps that are due and draws a frame. frameTicks is the
// real time since the last frame. timeFrozen holds the game nearly still, as
// while waiting for network players.
// A level that could not be loaded or started again: back to the level map,
// saying so. The level is gone, but loading it may have read some of the
// campaign's state: the profile, saved before, has it as it was. Returns
// what the frame functions do: 0 to quit, when even the menus can't open.
static int BackToLevelMap(bool continuing)
{
    ypaworld->_levelInfo.State = TLevelInfo::STATE_MENU;
    userdata.IgnoreScoreSaving = true;
    tmpSettingsSaved = 0;

    if ( !ypaworld->LoadSettings(fmt::sprintf("%s/user.txt", userdata.UserName), userdata.UserName,
                                 World::SDF_USER | World::SDF_SCORE | World::SDF_BUDDY | World::SDF_PROTO, false) ||
         !ypaworld->OpenGameShell() )
    {
        ypaworld->DeinitGameShell();
        return 0;
    }

    // A level left unfinished that can't be loaded isn't offered again
    if ( continuing )
        userdata.continueLevel = 0;

    userdata.ShowConfirmDialog(4, Locale::Text::Advanced(Locale::ADV_CANTLOAD), Locale::Text::Advanced(Locale::ADV_CANTLOADWHY), 1);

    GameScreenMode = GAME_SCREEN_MODE_MENU;
    world_update_arg.TimeStamp = 0;
    Input::Engine.QueryInput(&input_states);
    return 1;
}

int ProcessGameplayFrame(int32_t frameTicks, bool timeFrozen)
{
    bool draw = true;
    bool stepped = false;
    TInputState renderInput;

    // How far into the last step to draw. Frames that do not step normally
    // (pause, waiting for the network) draw where the last step ended.
    float stepFraction = 1.0;

    if ( benchmark.IsFrozen() )
    {
        // The same frame again: no time passes and the game does not step
        frameTicks = 0;
    }
    else if ( ypaworld->_gamePaused )
    {
        // The paused screen keeps drawing, and time runs for its blinking.
        // A key ends the pause; it does not also act in the game.
        input_states = TInputState();
        Input::Engine.QueryEvents(&input_states);
        input_states.Period = frameTicks;

        world_update_arg.DTime = frameTicks;
        world_update_arg.TimeStamp += frameTicks;
        world_update_arg.Input = &input_states;

        draw = false;
        simPendingTicks = 0;

        if ( !ypaworld->PausedFrame(&world_update_arg) )
            draw = true; // The pause ended, draw the game again
    }
    else if ( ypaworld->IsRewinding() )
    {
        // Going back through the last seconds as they were drawn: the game
        // doesn't step, and the controls wait. A frame that took longer than
        // the steps can catch up with, as the first drawing the level back
        // does, goes back as far as a step's time.
        input_states = TInputState();
        Input::Engine.QueryEvents(&input_states);

        if ( frameTicks > SimMaxStepsPerFrame * World::CVStepTicks )
            frameTicks = World::CVStepTicks;

        ypaworld->PlayRewind((double)frameTicks / World::CVStepTicks);

        // Back there, the next step comes at once, to draw on from there
        simPendingTicks = ypaworld->IsRewinding() ? 0 : World::CVStepTicks;
    }
    else
    {
        int32_t stepTicks = World::CVStepTicks;

        if ( timeFrozen )
        {
            // TODO(multiplayer): Network games have not been played since the
            // simulation moved to fixed steps. Check this freeze while waiting
            // for players, and that remote units still move smoothly between
            // network updates.

            // One step of 2 ticks per frame, as in the original: the network
            // keeps running while the game stands nearly still.
            stepTicks = 2;
            simPendingTicks = stepTicks;
        }
        else
        {
            // Screenshot sequences advance the game 40 ticks per picture
            if ( ypaworld->_screenShotSeq )
                frameTicks = 40;

            simPendingTicks += frameTicks;

            if ( simPendingTicks > SimMaxStepsPerFrame * World::CVStepTicks )
                simPendingTicks = SimMaxStepsPerFrame * World::CVStepTicks;

            // A level is not drawn before its first step, nor before a step
            // has placed the camera again after it was restored
            if ( ypaworld->_framesElapsed == 0 )
                simPendingTicks = World::CVStepTicks;
            else if ( !ypaworld->ReadyToDraw() && simPendingTicks < World::CVStepTicks )
                simPendingTicks = World::CVStepTicks;
        }

        while ( simPendingTicks >= stepTicks )
        {
            simPendingTicks -= stepTicks;

            input_states = TInputState();
            Input::Engine.QueryEvents(&input_states);
            input_states.Period = stepTicks;

            // Only the first step of a frame can have new key presses and
            // clicks; the frame's own keys (F9, F10, screenshots) see those.
            if ( !stepped )
                renderInput = input_states;

            stepped = true;

            world_update_arg.DTime = stepTicks;
            world_update_arg.TimeStamp += stepTicks;
            world_update_arg.Input = &input_states;

            draw = ypaworld->SimulationStep(&world_update_arg);

            lastStepInput = input_states;

            // Stop at a pause, or when the level ends, restarts, saves or loads
            // (handled below). STATE_PAUSED is the in-game menu: it runs on.
            int state = ypaworld->GetLevelInfo().State;

            if ( !draw || ypaworld->_gamePaused ||
                 (state != TLevelInfo::STATE_PLAYING && state != TLevelInfo::STATE_PAUSED) )
            {
                simPendingTicks = 0;
                break;
            }
        }

        // The time left over is how far into the next step real time is, so
        // draw that far between the last two steps. This shows the game up to
        // one step late, in exchange for smooth motion at any frame rate.
        if ( !timeFrozen )
            stepFraction = (float)simPendingTicks / (float)stepTicks;
    }

    if ( draw )
    {
        if ( !stepped )
        {
            renderInput = lastStepInput;
            ClearInputEvents(&renderInput);
        }

        TUpdateArgs renderArg = world_update_arg;
        renderArg.DTime = frameTicks;
        renderArg.Input = &renderInput;

        ypaworld->RenderFrame(&renderArg, stepFraction);

        if ( benchmark.IsActive() && !benchmark.FrameDrawn(ypaworld) )
            return 0; // Done, quit
    }

    const TLevelInfo &levelInfo = ypaworld->GetLevelInfo();

    switch( levelInfo.State )
    {
    case TLevelInfo::STATE_COMPLETED:
    case TLevelInfo::STATE_ABORTED:
    {
        ypaworld->DeleteLevel();

        // A custom level leaves the campaign's state as it was, won too
        if ( (tmpSettingsSaved || levelInfo.State == TLevelInfo::STATE_ABORTED || userdata.PlayingCustomLevel) &&
             !userdata.DirectStart )
        {
            if ( !ypaworld->LoadSettings("settings.tmp", 
                                         userdata.UserName,
                                         (World::SDF_BUDDY | World::SDF_PROTO | World::SDF_USER),
                                         false))
                return 0;

            tmpSettingsSaved = 0;
        }

        userdata.returnToTitle = false;

        GameScreenMode = GAME_SCREEN_MODE_UNKNOWN;
        world_update_arg.TimeStamp = 0;

        userdata.GameIsOver = true;

        // Started from the command line: the campaign screen, for the
        // debriefing, after which the game quits
        if ( userdata.DirectStart )
            userdata.EnvMode = ENVMODE_SINGLEPLAY;

        // A custom level from its page: the campaign screen for the
        // debriefing after a win, then the page, as at once when it's left
        if ( userdata.PlayingCustomLevel )
        {
            if ( levelInfo.State == TLevelInfo::STATE_COMPLETED )
            {
                userdata.EnvMode = ENVMODE_SINGLEPLAY;
            }
            else
            {
                ypaworld->_levelInfo.State = TLevelInfo::STATE_MENU;
                userdata.PlayingCustomLevel = false;
                userdata.EnvMode = ENVMODE_CUSTOMLEVELS;
            }
        }

        if ( ypaworld->OpenGameShell() )
        {
            GameScreenMode = GAME_SCREEN_MODE_MENU;
            Input::Engine.QueryInput(&input_states);
        }
        else
        {
            ypa_log_out("GameShell-Error!!!\n");
            ypaworld->DeinitGameShell();
            return 0;
        }
    }
    break;

    case TLevelInfo::STATE_RESTART:
    {
        ypaworld->DeleteLevel();

        if ( userdata.DirectStart )
        {
            if ( !StartDirectLevel() )
                return 0;
        }
        else if ( userdata.PlayingCustomLevel )
        {
            // As it started: with the prototypes and buddies it changed as
            // they were
            if ( !ypaworld->LoadSettings("settings.tmp", userdata.UserName, World::SDF_BUDDY | World::SDF_PROTO | World::SDF_USER, false) )
                return 0;

            return StartCustomLevel(false);
        }
        else if ( !ypaworld->RestartLevel() )
        {
            ypa_log_out("Warning, could not start the level again\n");
            return BackToLevelMap(false);
        }

        Input::Engine.QueryInput(&input_states);
    }
    break;

    case TLevelInfo::STATE_SAVE:
    {
        if ( !ypaworld->SaveGame( UserData::SaveGamePath(userdata.UserName) ) )
            ypa_log_out("Warning, Save error\n");

        Input::Engine.QueryInput(&input_states);
    }
    break;

    case TLevelInfo::STATE_LOAD:
    {
        ypaworld->DeleteLevel();

        if ( !ypaworld->LoadGame( UserData::SaveGamePath(userdata.UserName) ) )
        {
            ypa_log_out("Warning, load error\n");
            return BackToLevelMap(false);
        }

        Input::Engine.QueryInput(&input_states);
    }
    break;

    case TLevelInfo::STATE_REWIND:
        // Going back starts with the next frame
        ypaworld->RewindLevel();
        break;

    default:
        break;
    }

    return 1;
}

// Back from the replay viewer to where it was started from: the debriefing,
// shown as it ends, or the replays page. The campaign's state that setting
// the replay's level up read over is read back, as after a level. Saying so
// when the replay couldn't be watched. Returns what the frame functions do.
static int BackFromReplay(bool failed)
{
    GameScreenMode = GAME_SCREEN_MODE_UNKNOWN;

    if ( !failed )
        ypaworld->EndReplay();

    if ( !userdata.DirectStart &&
         !ypaworld->LoadSettings("settings.tmp", userdata.UserName, World::SDF_BUDDY | World::SDF_PROTO | World::SDF_USER, false) )
        return 0;

    if ( !ypaworld->OpenGameShell() )
    {
        ypaworld->DeinitGameShell();
        return 0;
    }

    if ( userdata.replayFromDebriefing && !ypaworld->ResumeDebriefing() )
        ypa_log_out("Could not show the debriefing again\n");

    if ( failed )
        userdata.ShowConfirmDialog(4, Locale::Text::Advanced(Locale::ADV_CANTOPENREPLAY), "", 1);

    GameScreenMode = GAME_SCREEN_MODE_MENU;
    world_update_arg.TimeStamp = 0;
    Input::Engine.QueryInput(&input_states);
    return 1;
}

// Back from a network game to the title menu, or out of the game when the
// command line started it. A server this machine ran for it ends with it.
static int BackFromNetworkGame()
{
    GameScreenMode = GAME_SCREEN_MODE_UNKNOWN;

    if ( ypaworld->PlayingNetworkGame() )
        ypaworld->EndReplay();

    bool toCustomLevels = userdata.netFromCustomLevels;
    userdata.LeaveNetwork();

    if ( netStart.Active() )
        return 0;

    if ( !ypaworld->LoadSettings("settings.tmp", userdata.UserName, World::SDF_BUDDY | World::SDF_PROTO | World::SDF_USER, false) )
        return 0;

    // A custom level watched goes back to their page
    userdata.EnvMode = toCustomLevels ? ENVMODE_CUSTOMLEVELS : ENVMODE_TITLE;

    if ( !ypaworld->OpenGameShell() )
    {
        ypaworld->DeinitGameShell();
        return 0;
    }

    GameScreenMode = GAME_SCREEN_MODE_MENU;
    world_update_arg.TimeStamp = 0;
    Input::Engine.QueryInput(&input_states);
    return 1;
}

// Leaves the menus for the replay viewer (EnvAction::ACTION_VIEW_REPLAY)
static int StartReplayViewer()
{
    if ( !userdata.DirectStart )
    {
        userdata.SaveSettings();

        if ( !userdata.SaveBuildProtoState() )
            return 0;
    }

    if ( userdata.replayFromDebriefing )
        ypaworld->KeepDebriefing();

    ypaworld->CloseGameShell();
    GameScreenMode = GAME_SCREEN_MODE_UNKNOWN;

    if ( !ypaworld->StartReplay(userdata.replayToView) )
    {
        ypa_log_out("Could not watch the replay %s\n", userdata.replayToView.c_str());
        return BackFromReplay(true);
    }

    GameScreenMode = GAME_SCREEN_MODE_REPLAY;
    Input::Engine.QueryInput(&input_states);
    return 1;
}

// Played on by the real time alone, as the game stepped
// Playing a network game: the time its interface hasn't stepped
// through yet
static int32_t playPendingTicks = 0;

static int ProcessReplayFrame(int32_t frameTicks)
{
    world_update_arg.DTime = frameTicks;

    if ( ypaworld->PlayingLive() && ypaworld->LivePaused() )
    {
        // Its host stopped the game: the interface doesn't step, nor does
        // the unit driven here. Any key of the host's lets it go on, as a
        // key ends a pause in a level.
        playPendingTicks = 0;

        input_states = TInputState();
        Input::Engine.QueryEvents(&input_states);
        ypaworld->PausedLiveKeys(&input_states);

        TInputState renderInput = input_states;
        ClearInputEvents(&renderInput);

        world_update_arg.Input = &renderInput;
        ypaworld->ReplayFrame(&world_update_arg);
        world_update_arg.Input = &input_states;
    }
    else if ( ypaworld->PlayingLive() )
    {
        // The game's interface takes the input a step at a time, as in a
        // level, and sends the controls the steps leave; the frame drawn
        // sees the first step's key presses and clicks
        TInputState renderInput;
        bool stepped = false;

        playPendingTicks = std::min(playPendingTicks + frameTicks, SimMaxStepsPerFrame * World::CVStepTicks);

        while ( playPendingTicks >= World::CVStepTicks && ypaworld->PlayingLive() )
        {
            playPendingTicks -= World::CVStepTicks;

            input_states = TInputState();
            Input::Engine.QueryEvents(&input_states);
            input_states.Period = World::CVStepTicks;

            if ( !stepped )
                renderInput = input_states;

            stepped = true;
            ypaworld->PlayStep(&input_states);
            lastStepInput = input_states;
        }

        if ( !stepped )
        {
            renderInput = lastStepInput;
            ClearInputEvents(&renderInput);
        }

        ypaworld->SetPlayStepFraction((float)playPendingTicks / World::CVStepTicks);

        world_update_arg.Input = &renderInput;
        ypaworld->ReplayFrame(&world_update_arg);
        world_update_arg.Input = &input_states;
    }
    else
    {
        playPendingTicks = 0;
        ypaworld->ReplayFrame(&world_update_arg);
    }

    // Started from the command line (--replay, --host, --join), the game
    // quits; a network game from the menus goes back to them
    if ( ypaworld->LeavingReplay() )
    {
        if ( ypaworld->PlayingNetworkGame() )
            return BackFromNetworkGame();

        return directStart.ReplayFile.empty() ? BackFromReplay(false) : 0;
    }

    return 1;
}

// --replay: the recording in the replay viewer, at --step's step
static bool StartDirectReplay()
{
    ypaworld->CloseGameShell();
    GameScreenMode = GAME_SCREEN_MODE_UNKNOWN;

    if ( !ypaworld->StartReplay(directStart.ReplayFile, directStart.HasStep ? directStart.Step : 0) )
    {
        ypa_log_out("Could not watch the replay the command line names\n");
        return false;
    }

    GameScreenMode = GAME_SCREEN_MODE_REPLAY;
    Input::Engine.QueryInput(&input_states);
    return true;
}

// The network game the menus' lobby has joined, as it runs: played or
// watched in the replay viewer
static int StartNetworkGame()
{
    std::unique_ptr<Net::Client> client = userdata.TakeNetClient();

    if ( !userdata.DirectStart )
    {
        userdata.SaveSettings();

        if ( !userdata.SaveBuildProtoState() )
            return 0;
    }

    ypaworld->CloseGameShell();
    GameScreenMode = GAME_SCREEN_MODE_UNKNOWN;

    World::Level level = client ? client->GetLevel() : World::Level();

    if ( !client || !ypaworld->StartWatching(std::move(client), level) )
    {
        ypa_log_out("Could not set up the network game's level %s\n", level.Identifier.c_str());
        return BackFromNetworkGame();
    }

    GameScreenMode = GAME_SCREEN_MODE_REPLAY;
    Input::Engine.QueryInput(&input_states);
    return 1;
}

int ProcessMenuFrame()
{
    userdata.GlobalTime = world_update_arg.TimeStamp;
    userdata.DTime = world_update_arg.DTime;
    userdata.Input = &input_states;

    ypaworld->ProcessGameShell();

    // Started from the command line, the shell only comes after the level:
    // the game quits where it would go back to the level map
    if ( userdata.DirectStart && ypaworld->GetLevelInfo().State == TLevelInfo::STATE_MENU )
        return 0;

    // A custom level's debriefing over: back to their page
    if ( userdata.PlayingCustomLevel && ypaworld->GetLevelInfo().State == TLevelInfo::STATE_MENU )
        userdata.BackToCustomLevels();
    
    if ( userdata.envAction.action == EnvAction::ACTION_QUIT )
        return 0;
    else if ( userdata.envAction.action == EnvAction::ACTION_VIEW_REPLAY )
        return StartReplayViewer();
    else if ( userdata.envAction.action == EnvAction::ACTION_PLAY_CUSTOM )
        return StartCustomLevel(true);
    else if ( userdata.envAction.action == EnvAction::ACTION_PLAY )
    {
        userdata.SaveSettings();
        ypaworld->CloseGameShell();

        GameScreenMode = GAME_SCREEN_MODE_UNKNOWN;

        if ( !userdata.SaveBuildProtoState() )
            return 0;

        TLevelLoadRequest loadRequest;
        loadRequest.lvlID = userdata.envAction.params[0];

        if ( !ypaworld->AdvancedCreateLevel(&loadRequest) )
        {
            ypa_log_out("Sorry, unable to init this level!\n");
            return BackToLevelMap(false);
        }
        GameScreenMode = GAME_SCREEN_MODE_GAME;
        Input::Engine.QueryInput(&input_states);
    }
    else if ( userdata.envAction.action == EnvAction::ACTION_LOAD || userdata.envAction.action == EnvAction::ACTION_CONTINUE )
    {
        GameScreenMode = GAME_SCREEN_MODE_UNKNOWN;

        const TLevelInfo &levelInfo = ypaworld->GetLevelInfo();

        // The saved game, or the level left unfinished, whose recording
        // goes on
        bool continuing = userdata.envAction.action == EnvAction::ACTION_CONTINUE;
        std::string file = continuing ? UserData::SessionPath(userdata.UserName) : UserData::SaveGamePath(userdata.UserName);

        userdata.SaveSettings();
        ypaworld->CloseGameShell();

        if ( !userdata.SaveBuildProtoState() )
            return 0;

        if ( !ypaworld->LoadGame(file) )
        {
            ypa_log_out("Error while loading level (level %d, User %s)\n", levelInfo.LevelID, userdata.UserName.c_str());
            return BackToLevelMap(continuing);
        }
        GameScreenMode = GAME_SCREEN_MODE_GAME;
        Input::Engine.QueryInput(&input_states);
    }
    else if ( userdata.envAction.action == EnvAction::ACTION_NETPLAY )
    {
        return StartNetworkGame();
    }

    return 1;
}


int ProcessNextFrame()
{
    ypaworld->UpdateScreenSize();

    // Gameplay reads input and advances time once per simulation step, in
    // ProcessGameplayFrame, and so does playing a network game, in
    // ProcessReplayFrame: here it only takes the time since the last frame
    bool gameplay = ( GameScreenMode == GAME_SCREEN_MODE_GAME );
    bool playingLive = ( GameScreenMode == GAME_SCREEN_MODE_REPLAY && ypaworld->PlayingLive() );

    input_states = TInputState();

    if ( gameplay || playingLive )
        input_states.Period = Input::Engine.QueryTimer();
    else
        Input::Engine.QueryInput(&input_states);

    int32_t frameTicks = input_states.Period;
    bool timeFrozen = userdata.ResetInputPeriod;

    if ( userdata.ResetInputPeriod )
    {
        input_states.Period = 1;
        userdata.ResetInputPeriod = false;
    }

    input_states.Period++;
    
    world_update_arg.Input = &input_states;

    if ( !gameplay )
    {
        world_update_arg.DTime = input_states.Period;
        world_update_arg.TimeStamp += input_states.Period;
    }
    

    // If mouse captured, enable releative mouse control
    if (ypaworld->_mouseGrabbed)
        System::SetReleativeMouse(true);
    else
        System::SetReleativeMouse(false);

    System::SetTextInput( GameScreenMode == GAME_SCREEN_MODE_MENU && userdata.IsTypingText() );
    
    if ( GameScreenMode == GAME_SCREEN_MODE_MENU )
    {
        return ProcessMenuFrame();
    }
    else if ( GameScreenMode == GAME_SCREEN_MODE_GAME )
    {
        return ProcessGameplayFrame(frameTicks, timeFrozen);
    }
    else if ( GameScreenMode == GAME_SCREEN_MODE_REPLAY )
    {
        return ProcessReplayFrame(frameTicks);
    }
    return 1;
}

int init_classesLists_and_variables()
{
    ypa_log__ypa_general_log();

    // Headless, nothing draws to log: started again, it would be emptied
    // under a game running in the same folder, as a server's host
    if ( !headless )
        init_d3dlog();

    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_nucleus>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_rsrc>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_bitmap>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_skeleton>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_ilbm>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_sklt>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_ade>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_area>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_base>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_bmpanim>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_amesh>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_particle>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_embed>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_idev>() );
    //Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_input>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_itimer>() );
    //Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_iwimp>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_sample>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_wav>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_button>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_winp>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_wintimer>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_ypaworld>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_ypabact>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_ypatank>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_yparobo>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_ypamissile>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_ypaflyer>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_ypacar>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_ypaufo>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_ypagun>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_3ds>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_image>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_Obj3D>() );

    return 1;
}

void deinit_globl_engines()
{
    if ( tform_inited )
        TF::Engine.Deinit();
    if ( input_inited )
        Input::Engine.Deinit();
    if ( audio_inited )
        SFXEngine::SFXe.deinit();

    ypa_log_out("Nucleus shutdown:\n");
}

int InitEngines()
{
    ypaworld = 0;
    GameScreenMode = GAME_SCREEN_MODE_UNKNOWN;
    userdata.clear();
    input_states = TInputState();
    world_update_arg = TUpdateArgs();

    if ( !init_classesLists_and_variables() )
    {
        LogStartupError("Couldn't open Nucleus!");
        deinit_globl_engines();
        return 0;
    }

    Common::Env.AddGlobalIniKey("input.wimp     = winp");
    Common::Env.AddGlobalIniKey("input.keyboard = winp");
    Common::Env.AddGlobalIniKey("input.slider[10] = winp:mousex");
    Common::Env.AddGlobalIniKey("input.slider[11] = winp:mousey");
    Common::Env.AddGlobalIniKey("input.slider[12] = winp:joyx winp:joyrudder");
    Common::Env.AddGlobalIniKey("input.slider[13] = winp:joyy");
    Common::Env.AddGlobalIniKey("input.slider[14] = winp:joythrottle");
    Common::Env.AddGlobalIniKey("input.slider[15] = winp:joyhatx");
    Common::Env.AddGlobalIniKey("input.slider[16] = winp:joyhaty");
    Common::Env.AddGlobalIniKey("input.button[16] = winp:joyb0");
    Common::Env.AddGlobalIniKey("input.button[17] = winp:joyb1");
    Common::Env.AddGlobalIniKey("input.button[18] = winp:joyb2");
    Common::Env.AddGlobalIniKey("input.button[19] = winp:joyb3");
    Common::Env.AddGlobalIniKey("input.button[20] = winp:joyb4");
    Common::Env.AddGlobalIniKey("input.button[21] = winp:joyb5");
    Common::Env.AddGlobalIniKey("input.button[22] = winp:joyb6");
    Common::Env.AddGlobalIniKey("input.button[23] = winp:joyb7");

    audio_inited = SFXEngine::SFXe.init(!headless);
    input_inited = Input::Engine.Init();
    tform_inited = TF::Engine.Init();

    if ( !audio_inited )
    {
        LogStartupError("Couldn't open audio engine!");
        deinit_globl_engines();
        return 0;
    }

    if ( !tform_inited )
    {
        LogStartupError("Couldn't open tform engine!");
        deinit_globl_engines();
        return 0;
    }
    if ( !input_inited )
    {
        LogStartupError("Couldn't open input engine!");
        deinit_globl_engines();
        return 0;
    }

    return 1;
}

int yw_initGameWithSettings()
{
    FSMgr::FileHandle *user_def = uaOpenFileAlloc("env:user.def", "r");

    std::string settingsFileName;

    if ( user_def )
    {
        std::string line;
        user_def->ReadLine(&line);

        settingsFileName = fmt::sprintf("save:%s/user.txt", line);

        FSMgr::FileHandle *user_txt = uaOpenFileAlloc(settingsFileName, "r");

        if ( user_txt )
        {
            delete user_txt;

            userdata.UserName = line;
            settingsFileName = fmt::sprintf("%s/user.txt", line);
        }
        else
        {
            ypa_log_out("Warning: default user file doesn't exist (%s)\n", settingsFileName.c_str());
            settingsFileName = fmt::sprintf("sdu7/user.txt");
            userdata.UserName = "SDU7";
        }

        delete user_def;
    }
    else
    {
        settingsFileName = fmt::sprintf("sdu7/user.txt");
        userdata.UserName = "SDU7";
        ypa_log_out("Warning: No default user set\n");
    }

    userdata.diskListActiveElement = -1;

    int profileIndex = 1;
    for ( ProfileList::iterator it = userdata.profiles.begin(); it != userdata.profiles.end(); it++ )
    {
        if ( !StriCmp(it->name, userdata.UserName) )
        {
            userdata.diskListActiveElement = profileIndex;
            break;
        }

        profileIndex++;
    }

    // Straight into a level or a network game from the command line: no
    // intro
    return ypaworld->LoadSettings(settingsFileName,
                                  userdata.UserName,
                                  World::SDF_ALL,
                                  true, !userdata.DirectStart && !netStart.Active()) != 0;
}

void ShutdownGame()
{
    if ( ypaworld )
    {
        if ( GameScreenMode == GAME_SCREEN_MODE_GAME )
        {
            ypaworld->DeleteLevel();
            ypaworld->DeinitGameShell();
        }
        else if ( GameScreenMode == GAME_SCREEN_MODE_REPLAY )
        {
            ypaworld->EndReplay();
            ypaworld->DeinitGameShell();
        }
        else if ( GameScreenMode == GAME_SCREEN_MODE_MENU )
        {
            userdata.SaveSettings();
            ypaworld->CloseGameShell();
            ypaworld->DeinitGameShell();
        }

        ypaworld->Delete();
    }

    // After a network game's client has left with its replay: a server this
    // machine started then ends at once, as its host leaves
    userdata.LeaveNetwork();

    // Recorded only for the debriefing, which is over
    if ( !temporaryRecording.empty() )
        std::remove(temporaryRecording.c_str());

    deinit_globl_engines();
}

int InitWorldAndShell()
{
    buildDate = "Jul 09 1998  23:52:47";
//    strcpy(buildDate, __DATE__);
//    strcat(buildDate, " ");
//    strcat(buildDate, __TIME__);

    ypaworld = Nucleus::CInit<NC_STACK_ypaworld>( { {NC_STACK_ypaworld::YW_ATT_BUILD_DATE, std::string(buildDate)} } );
    
    if ( !ypaworld )
    {
        ypa_log_out("Unable to init ypaworld.class\n");
        return 0;
    }

    if ( !ypaworld->InitGameShell(&userdata) )
    {
        ypa_log_out("Unable to init shell structure\n");
        return 0;
    }

    if ( !yw_initGameWithSettings() )
    {
        ypa_log_out("Unable to init game with default settings\n");
        return 0;
    }

    if ( !userdata.HasInited && !ypaworld->OpenGameShell())
    {
        ypa_log_out("Error: Unable to open Gameshell\n");
        return 0;
    }

    GameScreenMode = GAME_SCREEN_MODE_MENU;

    return 1;
}

void HandleMods()
{
    std::string modname;
    
    if (!System::CmdLine::Get("mod", &modname) || modname.empty())
        return;
    
    FSMgr::iNode *node = FSMgr::iDir::findNode("mods");
    
    if (!node || node->getType() != FSMgr::iNode::NTYPE_DIR)
        return;
    
    node->Detach();
    
    FSMgr::iNode *imod = ((FSMgr::iDir *)node)->getNode(modname);
    
    if (!imod || imod->getType() != FSMgr::iNode::NTYPE_DIR)
    {
        delete node;
        return;
    }
    
    imod->Detach();
    delete node;
    
    FSMgr::iDir *mod = dynamic_cast<FSMgr::iDir *>(imod);
    if (!mod)
    {
        delete imod;
        return;
    }

    // Detach original basepath "save" and "env" dirs
    FSMgr::iDir::GetRoot()->Detach("save");
    FSMgr::iDir::GetRoot()->Detach("env");
    
    // Make sure save and env created in mod dir and complete replace it
    FSMgr::iDir::GetRoot()->addNode( mod->MakeDir("save") );
    FSMgr::iDir::GetRoot()->addNode( mod->MakeDir("env") );
    
    FSMgr::iDir::GetRoot()->Override( mod );
    
    delete mod;
    
    World::AllowMods(true);
}

int InitGame()
{
    if ( InitEngines() )
    {
        std::string envDir;
        if (System::CmdLine::Get("env", &envDir))
            Common::Env.SetPrefix("env", envDir);

        if ( InitWorldAndShell() )
            return 1;
        deinit_globl_engines();
    }

    return 0;
}

uint32_t maxTicks = 1000/60; // init on 60FPS


// Started from a recording: the keyframe it went on from, for a recording
// that goes on from it
static bool resumedFromRecording = false;
static uint32_t resumedStep = 0;
static World::Recording resumedRecording;

// False, after saying why, when --host, --join and what goes with them
// don't go together with the rest. ReadDirectStart has read --headless.
static bool ReadNetStart()
{
    std::string value;

    if ( System::CmdLine::Get("host", &value) )
    {
        if ( !World::IsLevelIdentifier(value) )
        {
            System::CmdLine::PrintError("--host " + value + ": not a level's name, as main_021_drak");
            return false;
        }

        netStart.HostLevel = value;
    }

    if ( System::CmdLine::Get("join", &netStart.JoinAddress) && netStart.JoinAddress.empty() )
    {
        System::CmdLine::PrintError("--join needs ADDRESS");
        return false;
    }

    if ( !netStart.HostLevel.empty() && !netStart.JoinAddress.empty() )
    {
        System::CmdLine::PrintError("--host and --join: give one");
        return false;
    }

    if ( System::CmdLine::Get("callsign", &netStart.Callsign) && !netStart.Active() )
    {
        System::CmdLine::PrintError("--callsign needs --host or --join");
        return false;
    }

    if ( System::CmdLine::Get("faction", &value) )
    {
        char *end = NULL;
        long faction = std::strtol(value.c_str(), &end, 10);

        if ( !netStart.Active() || value.empty() || *end || faction < 1 || faction > 7 )
        {
            System::CmdLine::PrintError("--faction needs --host or --join and a faction from 1 to 7");
            return false;
        }

        if ( netStart.Server() )
        {
            System::CmdLine::PrintError("--faction: a server --headless plays no faction; those who join it do");
            return false;
        }

        netStart.Faction = faction;
    }

    if ( System::CmdLine::Get("port", &value) )
    {
        char *end = NULL;
        long port = std::strtol(value.c_str(), &end, 10);

        if ( netStart.HostLevel.empty() || value.empty() || *end || port < 1 || port > 65535 )
        {
            System::CmdLine::PrintError("--port needs --host and a port from 1 to 65535");
            return false;
        }

        netStart.Port = port;
    }

    if ( System::CmdLine::Get("lobby", &netStart.LobbyKey) && (!netStart.Server() || netStart.LobbyKey.empty()) )
    {
        System::CmdLine::PrintError("--lobby needs --host, --headless and KEY");
        return false;
    }

    if ( netStart.Active() && userdata.DirectStart )
    {
        System::CmdLine::PrintError("--host and --join start a game of their own; they don't go with --level, "
                                    "--load, --replay or --bench");
        return false;
    }

    if ( netStart.Active() && (System::CmdLine::Has("record") || System::CmdLine::Has("check-resume") ||
                               System::CmdLine::Has("ai-only") || System::CmdLine::Has("step")) )
    {
        System::CmdLine::PrintError("--host and --join go with --headless, --time-limit, --port, --faction and --callsign only");
        return false;
    }

    return true;
}

// Hosts or joins the network game the command line asks for, through the
// menus' lobby. If that fails, the menus stay where it failed, after saying
// why.
static void StartNetGame()
{
    if ( !netStart.HostLevel.empty() && ypaworld->LevelByIdentifier(netStart.HostLevel).Description.empty() )
    {
        System::CmdLine::PrintError("there is no level " + netStart.HostLevel);
        return;
    }

    if ( !userdata.StartNetworkGame(netStart.HostLevel, netStart.Port, netStart.JoinAddress, netStart.Callsign, netStart.Faction) )
    {
        if ( !netStart.HostLevel.empty() )
            System::CmdLine::PrintError(fmt::sprintf("can't host a game on port %d", (int)netStart.Port));
        else
            System::CmdLine::PrintError("can't join the game at " + netStart.JoinAddress);
    }
}

// False, after saying why, when the command line starts a level in more
// than one way, or names no level
static bool ReadDirectStart()
{
    std::string value;
    int ways = 0;

    if ( System::CmdLine::Get("level", &value) )
    {
        if ( !World::IsLevelIdentifier(value) )
        {
            System::CmdLine::PrintError("--level " + value + ": not a level's name, as main_021_drak");
            return false;
        }

        directStart.Level = value;
        ways++;
    }

    if ( System::CmdLine::Get("load", &directStart.SaveFile) )
    {
        if ( directStart.SaveFile.empty() )
        {
            System::CmdLine::PrintError("--load needs FILE");
            return false;
        }

        ways++;
    }

    if ( System::CmdLine::Get("step", &value) )
    {
        char *end = NULL;
        long step = std::strtol(value.c_str(), &end, 10);

        if ( value.empty() || *end || step < 0 )
        {
            System::CmdLine::PrintError("--step " + value + ": not a step");
            return false;
        }

        if ( directStart.SaveFile.empty() && !System::CmdLine::Has("replay") )
        {
            System::CmdLine::PrintError("--step needs --load or --replay of a recording");
            return false;
        }

        directStart.HasStep = true;
        directStart.Step = step;
    }

    if ( System::CmdLine::Get("replay", &directStart.ReplayFile) )
    {
        if ( directStart.ReplayFile.empty() )
        {
            System::CmdLine::PrintError("--replay needs FILE");
            return false;
        }

        ways++;
    }

    if ( benchmark.IsActive() )
    {
        if ( !World::IsLevelIdentifier(benchmark.GetLevel()) )
        {
            System::CmdLine::PrintError("--bench-level " + benchmark.GetLevel() + ": not a level's name, as main_021_drak");
            return false;
        }

        directStart.Level = benchmark.GetLevel();
        ways++;
    }

    if ( ways > 1 )
    {
        System::CmdLine::PrintError("--level, --load, --replay and --bench each start a level; give one");
        return false;
    }

    userdata.DirectStart = (ways == 1);

    headless = System::CmdLine::Has("headless");

    bool network = System::CmdLine::Has("host") || System::CmdLine::Has("join");

    if ( headless && (!userdata.DirectStart || benchmark.IsActive() || !directStart.ReplayFile.empty()) && !network )
    {
        System::CmdLine::PrintError("--headless needs --level, --load, --host or --join");
        return false;
    }

    aiOnly = System::CmdLine::Has("ai-only");

    if ( aiOnly && !headless )
    {
        System::CmdLine::PrintError("--ai-only needs --headless");
        return false;
    }

    if ( System::CmdLine::Get("time-limit", &value) )
    {
        char *end = NULL;
        long seconds = std::strtol(value.c_str(), &end, 10);

        if ( value.empty() || *end || seconds < 1 || seconds > 24 * 3600 )
        {
            System::CmdLine::PrintError("--time-limit " + value + ": not a number of seconds");
            return false;
        }

        if ( !headless )
        {
            System::CmdLine::PrintError("--time-limit needs --headless");
            return false;
        }

        headlessTimeLimit = seconds * 1024; // Timer ticks
    }

    if ( System::CmdLine::Get("check-resume", &value) )
    {
        char *end = NULL;
        long step = std::strtol(value.c_str(), &end, 10);

        if ( value.empty() || *end || step < 1 )
        {
            System::CmdLine::PrintError("--check-resume " + value + ": not a step");
            return false;
        }

        if ( !headless )
        {
            System::CmdLine::PrintError("--check-resume needs --headless");
            return false;
        }

        checkResumeStep = step;
    }

    if ( System::CmdLine::Get("record", &recordFile) )
    {
        if ( recordFile.empty() )
        {
            System::CmdLine::PrintError("--record needs FILE");
            return false;
        }

        if ( !userdata.DirectStart || benchmark.IsActive() || !directStart.ReplayFile.empty() )
        {
            System::CmdLine::PrintError("--record needs --level or --load");
            return false;
        }

        if ( checkResumeStep )
        {
            System::CmdLine::PrintError("--record and --check-resume don't go together");
            return false;
        }
    }

    if ( System::CmdLine::Has("record-full") )
    {
        if ( recordFile.empty() )
        {
            System::CmdLine::PrintError("--record-full needs --record");
            return false;
        }

        recordFull = true;
    }

    return true;
}

// Where a level started from the command line is recorded when --record
// doesn't say: a file of this process's own, gone when the game quits, so
// that games started at once don't write each other's
static const std::string &TemporaryRecordingPath()
{
    if ( temporaryRecording.empty() )
    {
        const char *dir = getenv("TMPDIR");

        if ( !dir )
            dir = getenv("TEMP");

        if ( !dir )
            dir = getenv("TMP");

#if defined(_WIN32)
        int pid = _getpid();
#else
        int pid = getpid();
#endif

        temporaryRecording = fmt::sprintf("%s/ua_source_level_%d.rec", dir ? dir : "/tmp", pid);
    }

    return temporaryRecording;
}

// Whether the level, saved game or replay the command line names is there
static bool CheckDirectStart()
{
    if ( !directStart.SaveFile.empty() || !directStart.ReplayFile.empty() )
    {
        const std::string &file = directStart.SaveFile.empty() ? directStart.ReplayFile : directStart.SaveFile;
        World::Recording recording;

        if ( !recording.Open(file) )
        {
            System::CmdLine::PrintError(file + " is no saved game or recording");
            return false;
        }

        return true;
    }

    directStart.Setup = ypaworld->LevelByIdentifier(directStart.Level);

    if ( directStart.Setup.Description.empty() )
    {
        System::CmdLine::PrintError("there is no level " + directStart.Level);
        return false;
    }

    // A level that names no faction to play, as one for network games, is
    // watched: in a window, hosted as --host hosts it
    directStart.Watched = !benchmark.IsActive() && !ypaworld->LevelPlayerFaction(directStart.Setup);

    if ( directStart.Watched && !headless && !recordFile.empty() )
    {
        System::CmdLine::PrintError("--record: level " + directStart.Level + " names no faction to play, so it's "
                                    "watched, hosted as --host hosts it; --headless records it");
        return false;
    }

    return true;
}

// Starts the level of a recording as it was at the keyframe --step names, or
// at its last
static bool StartFromRecording(const std::string &path)
{
    World::Recording &recording = resumedRecording;

    if ( !recording.Open(path) )
        return false;

    uint32_t step = directStart.HasStep ? directStart.Step : recording.Keyframes().back().Step;
    const World::KeyframeAt *at = recording.KeyframeAtOrBefore(step);

    if ( step > recording.LastStep() )
    {
        ypa_log_out("The recording %s ends at step %d, before %d\n", path.c_str(), recording.LastStep(), step);
        return false;
    }

    if ( !at || at->Step != step )
    {
        ypa_log_out("The level can't go on from step %d of %s, only from a keyframe, one every %d steps: the one before is %d\n",
                    step, path.c_str(), (int)World::Recorder::KeyframeSteps, at ? at->Step : 0);
        return false;
    }

    World::State::Image view, internal;

    if ( !recording.ReadKeyframe(step, view, internal) ||
         !World::State::Restore(ypaworld, recording.GetLevel(), view, internal, true) )
        return false;

    resumedFromRecording = true;
    resumedStep = step;
    return true;
}

// Leaves the menus for the level the command line names, and starts it again
// for Restart
static bool StartDirectLevel()
{
    ypaworld->CloseGameShell();
    GameScreenMode = GAME_SCREEN_MODE_UNKNOWN;

    bool started;

    if ( !directStart.SaveFile.empty() )
    {
        started = StartFromRecording(directStart.SaveFile);
    }
    else
    {
        // The same level whoever's profile it is
        ypaworld->_levelInfo.Buddies.clear();

        started = ypaworld->CreateLevel(directStart.Setup) != 0;
    }

    if ( !started )
    {
        ypa_log_out("Could not start the level the command line names\n");
        return false;
    }

    // A server plays no faction: its clients do, and the AI the rest, also
    // where a network level gives it no budgets. Nor is a level played that
    // names no faction to play.
    if ( aiOnly || netStart.Server() || directStart.Watched )
        ypaworld->LeaveFaction(ypaworld->LocalPlayer());

    if ( netStart.Server() )
    {
        for ( NC_STACK_ypabact *unit : ypaworld->_unitsList )
        {
            if ( unit->_bact_type == BACT_TYPES_ROBO && !ypaworld->FactionHasPlayers(unit->_owner) )
                ((NC_STACK_yparobo *)unit)->SetPlayerRun(false);
        }
    }

    // What the debriefing compares the end of the level with, as when the
    // level map starts a level. A recording's level has its start's.
    if ( !resumedFromRecording )
    {
        ypaworld->_lvlPrimevalTypeMap = ypaworld->_lvlTypeMap;
        ypaworld->_lvlPrimevalOwnMap = ypaworld->_lvlOwnMap;
    }

    // In a window, the debriefing after a win has the level's events from
    // its recording: unless --record names one, it goes to a temporary file,
    // not the profile. A recording's level goes on with it. A server's level
    // is recorded there too: what its clients get is what's recorded.
    if ( (!headless && recordFile.empty()) || (netStart.Server() && !ypaworld->_recorder.IsRecording()) )
    {
        bool recording = resumedFromRecording ?
                         ypaworld->_recorder.ContinueFrom(ypaworld, TemporaryRecordingPath(), resumedRecording, resumedStep) :
                         ypaworld->_recorder.Start(ypaworld, TemporaryRecordingPath(), "the command line");

        if ( !recording )
            ypa_log_out("The level isn't recorded, so its debriefing has no events\n");
    }

    GameScreenMode = GAME_SCREEN_MODE_GAME;

    if ( !headless )
        Input::Engine.QueryInput(&input_states);

    return true;
}

// Back to the custom levels page from a custom level that couldn't be
// started, saying so, with the campaign's state as before it. Returns what
// the frame functions do.
static int BackFromCustomLevel()
{
    ypaworld->_levelInfo.State = TLevelInfo::STATE_MENU;
    userdata.PlayingCustomLevel = false;
    userdata.EnvMode = ENVMODE_CUSTOMLEVELS;

    if ( !ypaworld->LoadSettings("settings.tmp", userdata.UserName, World::SDF_BUDDY | World::SDF_PROTO | World::SDF_USER, false) ||
         !ypaworld->OpenGameShell() )
    {
        ypaworld->DeinitGameShell();
        return 0;
    }

    userdata.ShowConfirmDialog(4, Locale::Text::Title(Locale::TITLE_CANTSTARTLEVEL), "", 1);

    GameScreenMode = GAME_SCREEN_MODE_MENU;
    world_update_arg.TimeStamp = 0;
    Input::Engine.QueryInput(&input_states);
    return 1;
}

// A custom level from its page (EnvAction::ACTION_PLAY_CUSTOM), played as
// --level plays it, but for the menus coming back after it; or started
// again, for Restart. Returns what the frame functions do.
static int StartCustomLevel(bool fromMenus)
{
    if ( fromMenus )
    {
        userdata.SaveSettings();
        ypaworld->CloseGameShell();

        if ( !userdata.SaveBuildProtoState() )
            return 0;

        userdata.PlayingCustomLevel = true;
    }

    GameScreenMode = GAME_SCREEN_MODE_UNKNOWN;

    // The same level whoever's profile it is
    ypaworld->_levelInfo.Buddies.clear();

    if ( !ypaworld->CreateLevel(userdata.customLevel) )
    {
        ypa_log_out("Could not start the custom level %s\n", userdata.customLevel.Identifier.c_str());
        return BackFromCustomLevel();
    }

    // What the debriefing compares the end of the level with
    ypaworld->_lvlPrimevalTypeMap = ypaworld->_lvlTypeMap;
    ypaworld->_lvlPrimevalOwnMap = ypaworld->_lvlOwnMap;

    // The debriefing after a win has the level's events from its recording,
    // in a temporary file, not the profile, as a level the command line
    // starts has
    if ( !ypaworld->_recorder.Start(ypaworld, TemporaryRecordingPath(), "the custom levels page") )
        ypa_log_out("The level isn't recorded, so its debriefing has no events\n");

    GameScreenMode = GAME_SCREEN_MODE_GAME;
    Input::Engine.QueryInput(&input_states);
    return 1;
}

// How a headless run has ended, or empty while it goes on
static std::string HeadlessOutcome(int32_t startTime)
{
    int state = ypaworld->GetLevelInfo().State;

    if ( state == TLevelInfo::STATE_COMPLETED )
        return "won";

    if ( state == TLevelInfo::STATE_ABORTED )
        return "aborted";

    // Nobody is there to leave the level, so these end it: a faction is
    // out when it has no units left
    uint32_t factionsLeft = ypaworld->FactionsWithUnits();
    int mine = ypaworld->LocalOwner();

    if ( mine > 0 )
    {
        if ( !(factionsLeft & (1u << mine)) )
            return "lost, the player's faction has no units left";

        if ( !(factionsLeft & ~(1u << mine)) )
            return "won, no enemy faction has units left";
    }

    // With no one playing, it's over when one faction is all that's left
    if ( mine <= 0 && !factionsLeft )
        return "over, no faction has units left";

    if ( mine <= 0 && !(factionsLeft & (factionsLeft - 1)) )
    {
        int faction = 0;
        while ( factionsLeft > 1u << faction )
            faction++;

        return fmt::sprintf("over, only faction %d has units left", faction);
    }

    if ( headlessTimeLimit && ypaworld->_timeStamp - startTime >= headlessTimeLimit )
        return "stopped at the time limit";

    return std::string();
}

// One headless step, with an empty input
static void HeadlessStep()
{
    input_states = TInputState();
    input_states.Period = World::CVStepTicks;

    world_update_arg.Input = &input_states;
    world_update_arg.DTime = World::CVStepTicks;
    world_update_arg.TimeStamp += World::CVStepTicks;

    TakeClientsRequests();
    TakeGameBackIfAsked();
    TakeClientsControls();
    ypaworld->SimulationStep(&world_update_arg);
    ServeStep();
}

// --check-resume: keeps the state, plays on, starts again from what was kept
// and plays the same steps again; each step's state must come out the same.
// Returns the report.
static std::string CheckResume(int32_t startTime, uint32_t step)
{
    const uint32_t CheckSteps = 600;
    const World::Level level = ypaworld->_level;
    const char *name = level.Identifier.c_str();

    World::State::Image kept = World::State::Capture(ypaworld);
    const uint32_t keptTimeStamp = world_update_arg.TimeStamp;

    // The steps as they went, packed: there can be many
    std::vector<std::string> played;
    for (uint32_t i = 0; i < CheckSteps && HeadlessOutcome(startTime).empty(); i++)
    {
        HeadlessStep();
        played.push_back(World::State::Pack(World::State::Capture(ypaworld)));
    }

    ypaworld->DeleteLevel();

    if ( !World::State::Restore(ypaworld, level, kept) )
        return fmt::sprintf("Level %s at step %d: can't start again from the kept state\n", name, step);

    world_update_arg.TimeStamp = keptTimeStamp;

    World::State::Schema schema = World::State::MakeSchema(ypaworld);

    std::string diff = World::State::Diff(schema, kept, World::State::Capture(ypaworld));
    if ( !diff.empty() )
        return fmt::sprintf("Level %s at step %d: the state read back isn't the one kept:\n%s", name, step, diff);

    for (size_t i = 0; i < played.size(); i++)
    {
        HeadlessStep();

        World::State::Image now = World::State::Capture(ypaworld);
        World::State::Image then;
        World::State::Unpack(played[i], then);

        if ( !(now.Objects == then.Objects) )
            return fmt::sprintf("Level %s at step %d: step %d after it differs (as played / started again):\n%s",
                                name, step, (int)i + 1, World::State::Diff(schema, then, now));
    }

    return fmt::sprintf("Level %s at step %d: the same for %d steps after it\n", name, step, (int)played.size());
}

// The host started the level again: as the server started it, played by
// those who play now, and everyone gets it anew. Its view goes before its
// first step, which then comes to everyone with its messages. False when it
// can't be started.
static bool RestartServedLevel()
{
    restartAsked = false;
    ypaworld->DeleteLevel();

    if ( !StartDirectLevel() )
        return false;

    server.ViewAnew();
    server.DropControls();
    servedStep = UINT32_MAX; // The new level's steps start over
    MatchClientsPlayers();
    ServeClients();
    hostNotice = Locale::Text::Feedback(Locale::FEEDBACK_HOSTRESTARTED);
    return true;
}

// Runs the level in steps, back to back, with an empty input, until it ends
static void RunHeadless()
{
    const int32_t startTime = ypaworld->_timeStamp; // Late for a saved game
    uint64_t startTicks = SDL_GetTicksNS(); // Later by the time a server stood still
    uint32_t steps = 0;
    std::string outcome;

    while ( outcome.empty() )
    {
        // A server goes at the game's own speed, keeping in touch between
        // steps, until the one who started it from their window leaves.
        // While they've stopped it, it doesn't step, and goes on from where
        // it stood, not catching up.
        if ( server.IsOpen() )
        {
            while ( !server.LeaderLeft() )
            {
                uint64_t due = startTicks + (uint64_t)steps * World::CVStepTicks * 1000000000ull / 1024;
                uint64_t now = SDL_GetTicksNS();

                if ( now >= due && !server.Paused() )
                    break;

                // Stood still, what's asked is done at once: those who
                // change faction do, and the host's game goes back or
                // starts again, still standing still there
                if ( server.Paused() )
                {
                    TakeClientsRequests();
                    TakeGameBackIfAsked();

                    if ( restartAsked && !RestartServedLevel() )
                    {
                        outcome = "ended, as it couldn't be started again";
                        break;
                    }
                }

                ServeClients();
                SDL_DelayNS(1000000);

                if ( server.Paused() )
                    startTicks += SDL_GetTicksNS() - now;
            }

            if ( !outcome.empty() )
                break;

            if ( server.LeaderLeft() )
            {
                outcome = "left by the one who hosted it";
                break;
            }
        }

        HeadlessStep();
        steps++;

        // Asked to start the level again during the step: after it, then
        // on at the game's speed, not catching up with the time it took
        if ( restartAsked )
        {
            uint64_t restartTicks = SDL_GetTicksNS();

            if ( !RestartServedLevel() )
            {
                outcome = "ended, as it couldn't be started again";
                break;
            }

            startTicks += SDL_GetTicksNS() - restartTicks;
            continue;
        }

        if ( steps == checkResumeStep )
        {
            std::string report = CheckResume(startTime, steps);
            fputs(report.c_str(), stdout);
            fflush(stdout);
            return;
        }

        outcome = HeadlessOutcome(startTime);
    }

    double seconds = (SDL_GetTicksNS() - startTicks) / 1e9;
    int32_t gameTime = (ypaworld->_timeStamp - startTime) / 1024;

    std::string report = fmt::sprintf("Level %s %s after %d:%02d of game time: %d steps in %.1f s, %.0f times real time\n",
                                      ypaworld->_level.Identifier, outcome, gameTime / 60, gameTime % 60, steps, seconds,
                                      seconds > 0.0 ? gameTime / seconds : 0.0);
    fputs(report.c_str(), stdout);
    fflush(stdout); // Before anything at exit can end the program
    ypa_log_out("%s", report.c_str());
}

// --join with --headless: the game read as it comes, nothing shown; every
// 600 steps a hash of the view then, to compare with the server's, and at
// the end what came and how fast. In its lobby, it waits for the game to
// start. --time-limit stops it after that much game time.
static void RunHeadlessJoin()
{
    Net::Client client;
    client.KeepViewHashes(600);

    if ( client.Connect(netStart.JoinAddress, netStart.Callsign.empty() ? "client" : netStart.Callsign, 10000) != Net::JOIN_OK )
    {
        printf("Could not join the game at %s\n", netStart.JoinAddress.c_str());
        return;
    }

    // To play, or only to watch; in the lobby, ready at once, with no one
    // here to say so
    client.JoinFaction(netStart.Faction);
    client.SetReady(true);

    uint64_t deadline = SDL_GetTicks() + 10000;

    while ( !client.HasView() && (SDL_GetTicks() < deadline || (client.HasLobby() && !client.GetLobby().Started)) )
    {
        if ( !client.Update() )
            break;

        SDL_Delay(5);
    }

    if ( !client.HasView() )
    {
        printf("The game at %s sent no view\n", netStart.JoinAddress.c_str());
        return;
    }

    const uint32_t firstStep = client.LastStep();
    const uint64_t startTicks = SDL_GetTicksNS();
    size_t hashesShown = 0;
    uint32_t player = 0;

    // The longest wait for the next step, as when packets were lost
    uint32_t lastStep = firstStep;
    uint64_t lastStepTicks = startTicks, longestWait = 0;

    printf("Joined level %s at step %u\n", client.GetLevel().Identifier.c_str(), firstStep);
    fflush(stdout);

    while ( client.Update() )
    {
        if ( client.LastStep() != lastStep )
        {
            longestWait = std::max(longestWait, SDL_GetTicksNS() - lastStepTicks);
            lastStep = client.LastStep();
            lastStepTicks = SDL_GetTicksNS();
        }

        if ( client.Player() != player )
        {
            player = client.Player();
            printf("Playing as player %u from step %u\n", player, client.LastStep());
        }

        for ( ; hashesShown < client.ViewHashes().size(); hashesShown++ )
            printf("step %u view %016llx\n", client.ViewHashes()[hashesShown].first,
                   (unsigned long long)client.ViewHashes()[hashesShown].second);

        fflush(stdout);

        // By the steps that came: their numbers start over when the level
        // is started again
        if ( headlessTimeLimit && (int64_t)client.StepsReceived() * World::CVStepTicks >= headlessTimeLimit )
            break;

        SDL_DelayNS(1000000);
    }

    double seconds = (SDL_GetTicksNS() - startTicks) / 1e9;
    printf("Got %u steps in %.1f s: %llu bytes, %.1f KB/s (%.1f KB/s unpacked), the longest wait for a step %.0f ms%s\n",
           client.StepsReceived(), seconds, (unsigned long long)client.BytesReceived(),
           seconds > 0 ? client.BytesReceived() / 1024.0 / seconds : 0.0, seconds > 0 ? client.BytesUnpacked() / 1024.0 / seconds : 0.0,
           longestWait / 1e6, client.Ended() ? ", the game ended" : "");
    fflush(stdout);
}

// --host --headless: the server. In its lobby (--lobby), it waits for the
// one with the key to start the game, or to leave; then it runs the level
// until it's over. False when it couldn't open or start.
static bool RunServer()
{
    World::Level level = ypaworld->LevelByIdentifier(netStart.HostLevel);

    if ( level.Description.empty() )
    {
        System::CmdLine::PrintError("there is no level " + netStart.HostLevel);
        return false;
    }

    if ( !server.Open(netStart.Port, level.Identifier, ypaworld->LevelName(level), ypaworld->LevelFactions(level) & 0xFE,
                      netStart.LobbyKey) )
    {
        System::CmdLine::PrintError(fmt::sprintf("can't host a game on port %d", (int)netStart.Port));
        return false;
    }

    printf("Hosting level %s on port %d\n", level.Identifier.c_str(), (int)netStart.Port);
    fflush(stdout);

    // Its leader joins as soon as it runs, from the window that started it
    if ( !netStart.LobbyKey.empty() )
    {
        uint64_t deadline = SDL_GetTicks() + 30000;

        while ( !server.StartAsked() )
        {
            server.Service();

            if ( server.LeaderLeft() || (!server.LeaderCame() && SDL_GetTicks() > deadline) )
            {
                printf("Left in the lobby\n");
                server.Close();
                return true;
            }

            SDL_Delay(5);
        }

        server.Start();
    }

    directStart.Level = level.Identifier;
    directStart.Setup = level;

    if ( !StartDirectLevel() )
    {
        server.Close();
        return false;
    }

    // What clients read the units they drive with
    server.SetUnitSchema(World::State::MakeUnitSchema(ypaworld));

    RunHeadless();
    server.Close();
    return true;
}

// --list-levels: the levels --level, --host and --bench-level take, a line
// each, the name first: the game's own, the campaign's and those for network
// games, then the profile's custom levels; and whom the player plays, or that
// it's watched, and the level's title
static void ListLevels()
{
    struct Row
    {
        std::string Name;
        std::string Kind;
        std::string Plays;
        std::string Title;
    };

    std::vector<Row> rows;
    const auto &regions = ypaworld->_globalMapRegions.MapRegions;

    auto plays = [](int faction) { return faction ? fmt::sprintf("faction %d", faction) : std::string("watched"); };

    for (size_t i = 1; i < regions.size(); i++)
    {
        if ( regions[i].Status == TMapRegionInfo::STATUS_NONE )
            continue;

        World::Level level = ypaworld->ListedLevel(i);
        rows.push_back({level.Identifier, regions[i].Status == TMapRegionInfo::STATUS_NETWORK ? "network" : "campaign",
                        plays(ypaworld->LevelPlayerFaction(level)), ypaworld->LevelName(level)});
    }

    std::sort(rows.begin(), rows.end(), [](const Row &a, const Row &b) { return a.Name < b.Name; });

    for ( const TCustomLevelFile &custom : userdata.ReadCustomLevels() )
        rows.push_back({custom.Level.Identifier, "custom", plays(custom.Faction), custom.Title});

    size_t nameWidth = 0;

    for ( const Row &row : rows )
        nameWidth = std::max(nameWidth, row.Name.size());

    for ( const Row &row : rows )
        printf("%-*s  %-8s  %-9s  %s\n", (int)nameWidth, row.Name.c_str(), row.Kind.c_str(), row.Plays.c_str(), row.Title.c_str());

    fflush(stdout);
}

int main(int argc, char *argv[])
{
    switch ( System::CmdLine::Parse(argc, argv) )
    {
    case System::CmdLine::PARSE_HELP:
        return 0;

    case System::CmdLine::PARSE_ERROR:
        return 2;

    default:
        break;
    }
    
    System::IniConf::Init();
    FSMgr::iDir::setBaseDir("");
    
    HandleMods();
    
    System::IniConf::ReadFromNucleusIni();
    
    if (System::IniConf::DevMode.Get<bool>() || System::CmdLine::Has("devmode"))
        World::AllowMods(true);        

    benchmark.ReadCommandLine();

    if ( !ReadDirectStart() || !ReadNetStart() )
        return 2;

    // Listing the levels starts nothing; the game is read as a run without
    // a window reads it, writing nothing to the profile
    if ( System::CmdLine::Has("list-levels") )
    {
        if ( userdata.DirectStart || netStart.Active() || headless )
        {
            System::CmdLine::PrintError("--list-levels starts nothing: it goes with --env, --mod and --devmode only");
            return 2;
        }

        listLevels = true;
        headless = true;
        userdata.DirectStart = true;
    }

    // A network game without a window, the server or a client that shows
    // nothing, writes nothing to the profile either; a server logs apart,
    // as its host's game may run in the same folder
    if ( headless && netStart.Active() )
        userdata.DirectStart = true;

    if ( netStart.Server() )
        ypa_log_set_file("env/ypa_server_log.txt");

    // A server that hosting in a window starts is the game again, with the
    // game folder's setup that this one has
    {
        std::vector<std::string> passedOn;
        std::string value;

        if ( System::CmdLine::Get("env", &value) )
            passedOn.insert(passedOn.end(), {"--env", value});

        if ( System::CmdLine::Get("mod", &value) )
            passedOn.insert(passedOn.end(), {"--mod", value});

        if ( System::CmdLine::Has("devmode") )
            passedOn.push_back("--devmode");

        Net::ServerProcess::SetProgram(argc > 0 ? argv[0] : NULL, passedOn);
    }
    
    System::Init(headless);
    
    GFX::Engine.Init(headless);

    if ( !headless )
        System::Movie.Init();

    if ( !InitGame() )
        return 0;

    System::IniConf::ReadFromNucleusIni();

    if ( listLevels )
    {
        ListLevels();
        ShutdownGame();
        GFX::Engine.Deinit();
        System::Deinit();
        return 0;
    }

    if ( headless && netStart.Active() )
    {
        ypaworld->setYW_dontRender(true);

        bool ran = true;

        if ( !netStart.HostLevel.empty() )
            ran = RunServer();
        else
            RunHeadlessJoin();

        ShutdownGame();
        GFX::Engine.Deinit();
        System::Deinit();
        return ran ? 0 : 1;
    }

    if ( userdata.DirectStart )
    {
        // Headless, the simulation steps leave out the controls and the
        // in-game interface. Else the benchmark runs fullscreen: the
        // display's resolution every time, and frame times that vary much
        // less than in a window. A level goes as the profile has it.
        if ( headless )
            ypaworld->setYW_dontRender(true);
        else if ( benchmark.IsActive() )
            ypaworld->SetWindowed(false);

        bool started = false;

        if ( CheckDirectStart() )
        {
            // A level no one plays, in a window: watched as --host has it
            if ( directStart.Watched && !headless )
            {
                netStart.HostLevel = directStart.Level;
                userdata.DirectStart = false;
                started = true;
            }
            else
            {
                started = directStart.ReplayFile.empty() ? StartDirectLevel() : StartDirectReplay();
            }
        }

        if ( !started )
        {
            ShutdownGame();
            GFX::Engine.Deinit();
            System::Deinit();
            return 1;
        }

        // Only the first start: a restart ends the recording, as it ends the
        // level
        if ( !recordFile.empty() && userdata.DirectStart )
        {
            bool recording;

            ypaworld->_recorder.SetFull(recordFull);

            if ( resumedFromRecording )
                recording = ypaworld->_recorder.ContinueFrom(ypaworld, recordFile, resumedRecording, resumedStep);
            else
                recording = ypaworld->_recorder.Start(ypaworld, recordFile, "level " + ypaworld->_level.Identifier);

            if ( !recording )
            {
                System::CmdLine::PrintError("can't write " + recordFile);
                ShutdownGame();
                GFX::Engine.Deinit();
                System::Deinit();
                return 1;
            }
        }

        if ( headless )
        {
            RunHeadless();
            ShutdownGame();
            GFX::Engine.Deinit();
            System::Deinit();
            return 0;
        }
    }

    if ( netStart.Active() )
        StartNetGame();

    uint32_t ticks = 0;

//    int fps = 0;
//    uint32_t fpstick = SDL_GetTicks() + 1000;

    while ( true )
    {

        if (GFX::Engine.FpsMaxTicks == 0)
        {
            if ( !ProcessNextFrame() )
                break;

            if ( System::ProcessEvents() )
                break;
        }
        else
        {
            uint32_t curTick = SDL_GetTicks();

            if (curTick >= ticks)
            {
                if ( !ProcessNextFrame() )
                    break;

                if ( System::ProcessEvents() )
                    break;

                ticks = curTick;

                uint32_t diffTick = SDL_GetTicks() - curTick;

                if (diffTick < GFX::Engine.FpsMaxTicks)
                {
                    uint16_t delay = GFX::Engine.FpsMaxTicks - diffTick;
                    ticks += delay;

                    System::PerfStats::Timer perf(System::PerfStats::SEC_IDLE);
                    SDL_Delay(delay);
                }
            }
            else
            {
                System::PerfStats::Timer perf(System::PerfStats::SEC_IDLE);
                SDL_Delay(1);
            }
        }

//        fps++;
//        if (SDL_GetTicks() > fpstick)
//        {
//            printf("fps %d\n", fps);
//            fpstick = SDL_GetTicks() + 1000;
//            fps = 0;
//        }

    }

    ShutdownGame();

    GFX::Engine.Deinit();
    System::Deinit();

    return 0;
}
