#include <algorithm>
#include <cstdlib>
#include <SDL3/SDL_timer.h>

#include "yw.h"
#include "button.h"
#include "net/client.h"
#include "net/lan.h"
#include "net/serverprocess.h"
#include "log.h"
#include "fmtlib/printf.h"

// The network screens: the games on the local network, which can be joined
// as they're found, or another server by its address, the call sign; the
// level a host chooses; and the lobby, where everyone chooses what to play
// and the one who hosts starts the game. The game itself runs in a server,
// which a host's machine starts (Net::ServerProcess); everyone joins it as a
// client.

void AddChatMessage(NC_STACK_ypaworld *yw, const std::string &sender, const std::string &text);
void PlayChatVoiceSample(NC_STACK_ypaworld *yw, int arg);

// How long a client waits for a server it started to take it in
constexpr uint32_t HostJoinWaitMs = 15000;

// Whether a race of the four whose icons the lobby shows
static bool HasIcon(uint8_t owner)
{
    return owner == World::OWNER_RESIST || owner == World::OWNER_GHOR || owner == World::OWNER_MYKO || owner == World::OWNER_TAER;
}

std::string UserData::LobbyFactionName(uint8_t owner)
{
    switch ( owner )
    {
    case World::OWNER_RESIST:
        return Locale::Text::Advanced(Locale::ADV_RESIST);
    case World::OWNER_SULG:
        return Locale::Text::Advanced(Locale::ADV_SULG);
    case World::OWNER_MYKO:
        return Locale::Text::Advanced(Locale::ADV_MYKO);
    case World::OWNER_TAER:
        return Locale::Text::Advanced(Locale::ADV_TAER);
    case World::OWNER_BLACK:
        return Locale::Text::Advanced(Locale::ADV_BLKSCT);
    case World::OWNER_GHOR:
        return Locale::Text::Advanced(Locale::ADV_GHOR);
    default:
        return fmt::sprintf(Locale::Text::Netdlg(Locale::NETDLG_FACTION), (int)owner);
    }
}

// The first network screen: the games found on the local network, looked
// for while it shows, and the call sign, typed there
void UserData::ShowServerList()
{
    netSelMode = NETSCREEN_SERVERS;
    netSel = 0;
    netSelServer = 0;
    network_listvw.firstShownEntries = 0;
    network_listvw.selectedEntry = 0;

    netName = netPlayerName;
    netNameCurPos = netName.size();

    if ( !netFinder )
        netFinder = new Net::LanFinder;

    p_YW->GuiWinClose( &network_listvw );
    p_YW->GuiWinOpen( &network_listvw );
}

// The games found so far, the one chosen kept chosen as others come and go:
// the first, until another is, and the one in its row when it's gone
void UserData::UpdateServerList()
{
    if ( !netFinder )
        return;

    netFinder->Update();

    const std::vector<Net::LanFinder::Found> &games = netFinder->Games();
    int row = -1;

    for (size_t i = 0; i < games.size(); i++)
    {
        if ( games[i].Id == netSelServer )
            row = i;
    }

    if ( row < 0 )
        row = std::max(0, std::min((int)netSel, (int)games.size() - 1));

    netSel = row;
    netSelServer = row < (int)games.size() ? games[row].Id : 0;
    network_listvw.selectedEntry = row;
}

// Refresh: the games looked for anew, the first chosen
void UserData::RefreshServerList()
{
    if ( netFinder )
        netFinder->Refresh();

    netSel = 0;
    netSelServer = 0;
}

// Out of the level to host, or the lobby, back to the list of games
void UserData::BackToServerList()
{
    LeaveNetwork();
    ShowServerList();
}

void UserData::StopLookingForGames()
{
    delete netFinder;
    netFinder = NULL;
}

// The call sign typed on the list of games, for the game joined or hosted
// next: the one before, if nothing was typed
void UserData::TakeCallsign()
{
    if ( netSelMode == NETSCREEN_SERVERS && !netName.empty() )
        netPlayerName = netName;
}

// Join: the game chosen in the list
void UserData::JoinSelectedServer()
{
    if ( !netFinder || netSel < 0 || netSel >= (int)netFinder->Games().size() )
        return;

    std::string address = netFinder->Games()[netSel].Address;

    TakeCallsign();
    ConnectToServer(address);
}

// Connect by IP: a box asks for the server's address, the one typed last
// to begin with
void UserData::ShowAddressBox()
{
    netAddressCurPos = netAddress.size();
    ShowConfirmDialog(CONFIRM_SERVER_ADDRESS, Locale::Text::Netdlg(Locale::NETDLG_SERVERADDRESS), " ", 0);
}

// The box's address, once it has closed
void UserData::ConnectToTypedAddress()
{
    if ( netAddress.empty() )
        return;

    TakeCallsign();
    ConnectToServer(netAddress);
}

// Create Server: the level to host it on next
void UserData::CreateServer()
{
    TakeCallsign();
    StopLookingForGames();

    isHost = true;
    netSel = -1;
    netSelMode = NETSCREEN_CHOOSE_MAP;
    network_listvw.firstShownEntries = 0;
    network_listvw.selectedEntry = 0;

    p_YW->GuiWinClose( &network_listvw );
    p_YW->GuiWinOpen( &network_listvw );
}

// From the title menu to the network game the command line hosts (a level,
// started at once) or joins (an address), as if chosen in the menus: to its
// lobby, which the game leaves as soon as the game runs. False when it
// can't.
bool UserData::StartNetworkGame(const std::string &hostLevel, uint16_t port, const std::string &address, const std::string &callsign,
                                int faction)
{
    GameShellUiOpenNetwork();

    if ( !callsign.empty() )
        netName = callsign;

    netPort = port;
    netFaction = faction;

    if ( !hostLevel.empty() )
    {
        CreateServer();
        netLevelIdentifier = hostLevel;
        netLevelName = p_YW->LevelName(p_YW->LevelByIdentifier(hostLevel));
        netSel = 0;
        netStartAtOnce = true;
        AfterMapChoose();
    }
    else
    {
        TakeCallsign();
        ConnectToServer(address);
    }

    // The faction and the start at once were for this game only: when it
    // can't be had, what the menus try next is chosen there. The port stays,
    // as the menus have no say in it.
    netFaction = -1;
    netStartAtOnce = false;

    return netSelMode == NETSCREEN_INSESSION;
}

// Joins the game at the address: its lobby, or the game itself if it runs
void UserData::ConnectToServer(std::string address)
{
    CloseNetwork();

    netClient = new Net::Client;

    if ( netClient->Connect(address, netPlayerName, 10000) != Net::JOIN_OK )
    {
        delete netClient;
        netClient = NULL;

        ShowConfirmDialog(4, fmt::sprintf(Locale::Text::Netdlg(Locale::NETDLG_CANTJOIN), address), "", 1);
        return;
    }

    // As the server knows them: another player may have had the name
    netPlayerName = netClient->MyName();

    if ( netFaction >= 0 )
        netClient->JoinFaction(netFaction);

    StopLookingForGames();

    netSel = -1;
    netSelMode = NETSCREEN_INSESSION;
    netName = "";
    netNameCurPos = 0;
    rdyStart = false;
    network_listvw.firstShownEntries = 0;
    network_listvw.selectedEntry = 0;
    p_YW->GuiWinOpen( &network_listvw );
}

// The level chosen: the host starts its server and joins it as the one who
// starts the game
void UserData::AfterMapChoose()
{
    if ( netSel < 0 || netLevelIdentifier.empty() )
        return;

    CloseNetwork();

    uint16_t port = netPort ? netPort : Net::DEFAULT_PORT;

    // The server reads the levels of the profile the game was last played
    // with, its custom levels too: this one's
    SaveProfileName();

    netServer = new Net::ServerProcess;
    netClient = new Net::Client;

    bool joined = false;

    if ( netServer->Start(netLevelIdentifier, port) )
    {
        // It takes its time to load the game
        uint64_t deadline = SDL_GetTicks() + HostJoinWaitMs;

        while ( !joined && netServer->Running() && SDL_GetTicks() < deadline )
        {
            Net::JoinResult result = netClient->Connect(fmt::sprintf("127.0.0.1:%d", (int)port), netPlayerName, 1000);

            if ( result == Net::JOIN_OK )
                joined = true;
            else if ( result != Net::JOIN_NO_ANSWER )
                break;
        }

        // What answered is this server only once it takes the key: not
        // another one already on the port, beside which this one can't open
        // it and ends
        if ( joined )
        {
            netClient->SendKey(netServer->Key());

            while ( joined && !netClient->Leads() )
            {
                SDL_Delay(5);
                joined = netClient->Update() && netServer->Running() && SDL_GetTicks() < deadline;
            }
        }
    }

    if ( !joined )
    {
        CloseNetwork();
        ShowConfirmDialog(4, Locale::Text::Advanced(Locale::ADV_CANTHOST), "", 1);
        return;
    }

    netPlayerName = netClient->MyName();

    if ( netFaction >= 0 )
        netClient->JoinFaction(netFaction);

    if ( netStartAtOnce )
        netClient->StartGame();

    netSel = -1;
    netSelMode = NETSCREEN_INSESSION;
    netName = "";
    netNameCurPos = 0;
    rdyStart = true;
    network_listvw.firstShownEntries = 0;
    network_listvw.selectedEntry = 0;
}

// A menu frame of a network game: the lobby and its messages as they come,
// and once the game runs, off to it
void UserData::UpdateNetwork()
{
    if ( !netClient )
        return;

    if ( !netClient->Update() )
    {
        // The host left, or the server ended or can't be reached: back to
        // the list of games
        bool hosted = netServer != NULL;
        LeaveNetwork();
        ShowServerList();

        ShowConfirmDialog(4, Locale::Text::Netdlg(hosted ? Locale::NETDLG_SERVERENDED : Locale::NETDLG_GAMEENDED), "", 1);
        return;
    }

    for ( const Net::Client::Chat &chat : netClient->TakeChat() )
    {
        AddChatMessage(p_YW, chat.Name, chat.Text);

        int voiceId = strtol(chat.Text.c_str(), NULL, 0);

        if ( voiceId > 0 && chat.From != netClient->MyId() )
            PlayChatVoiceSample(p_YW, voiceId);
    }

    if ( netClient->HasLobby() )
    {
        const Net::Lobby &lobby = netClient->GetLobby();

        netLevelName = lobby.LevelName.empty() ? lobby.LevelIdentifier : lobby.LevelName;

        if ( const Net::Lobby::Member *me = lobby.Find(netClient->MyId()) )
        {
            isHost = me->Leader;
            rdyStart = me->Ready;
        }
    }

    // The game runs: the viewer takes the client over
    if ( netClient->HasView() )
    {
        envAction.action = EnvAction::ACTION_NETPLAY;
        network_listvw.firstShownEntries = 0;
    }
}

// What they'll play, in the lobby
void UserData::LobbyChooseFaction(uint8_t owner)
{
    if ( netClient )
        netClient->JoinFaction(owner);
}

// The lobby's last choice: to watch, or one of the level's factions without
// an icon, one after the other
void UserData::LobbyCycleOtherChoice()
{
    if ( !netClient || !netClient->HasLobby() )
        return;

    const Net::Lobby &lobby = netClient->GetLobby();
    const Net::Lobby::Member *me = lobby.Find(netClient->MyId());
    uint8_t now = me ? me->Faction : 0;

    // The choices in order: watching, then the factions without icons
    std::vector<uint8_t> choices = {0};

    for (uint8_t owner = 1; owner < 8; owner++)
    {
        if ( (lobby.Factions & (1 << owner)) && !HasIcon(owner) )
            choices.push_back(owner);
    }

    size_t next = 0;

    for (size_t i = 0; i < choices.size(); i++)
    {
        if ( choices[i] == now )
            next = (i + 1) % choices.size();
    }

    // From a race with an icon, to watching first
    if ( HasIcon(now) )
        next = 0;

    netClient->JoinFaction(choices[next]);
}

// What the lobby's last choice button says: what it chose, if it did, else
// what it chooses
std::string UserData::LobbyOtherChoiceText() const
{
    if ( !netClient || !netClient->HasLobby() )
        return Locale::Text::Netdlg(Locale::NETDLG_WATCH);

    const Net::Lobby::Member *me = netClient->GetLobby().Find(netClient->MyId());

    if ( me && me->Faction && !HasIcon(me->Faction) )
        return LobbyFactionName(me->Faction);

    return Locale::Text::Netdlg(Locale::NETDLG_WATCH);
}

void UserData::LobbySetReady(bool ready)
{
    rdyStart = ready;

    if ( netClient )
        netClient->SetReady(ready);
}

// The message typed, to everyone in the lobby
void UserData::LobbySendChat()
{
    if ( netName.empty() || !netClient )
        return;

    netClient->SendChat(netName.substr(0, 64));

    netName.clear();
    netNameCurPos = 0;
}

// The host starts the game
void UserData::StartNetGame()
{
    if ( netClient && isHost )
        netClient->StartGame();
}

std::unique_ptr<Net::Client> UserData::TakeNetClient()
{
    std::unique_ptr<Net::Client> client(netClient);
    netClient = NULL;
    return client;
}

// The client leaves the game, and the server this machine started, which
// ends as its host leaves, ends
void UserData::CloseNetwork()
{
    delete netClient;
    netClient = NULL;

    if ( netServer )
    {
        netServer->Stop(3000);
        delete netServer;
        netServer = NULL;
    }
}

// Out of the network game, whatever stage it's at, back to its first screen,
// which then looks for games when it shows again
void UserData::LeaveNetwork()
{
    CloseNetwork();
    StopLookingForGames();

    netSelMode = NETSCREEN_SERVERS;
    network_listvw.firstShownEntries = 0;
    netSel = -1;
    nInputMode = 0;
    isHost = false;
    rdyStart = false;
    netLevelIdentifier.clear();
    netLevelName.clear();
    netFaction = -1;
    netStartAtOnce = false;
    netFromCustomLevels = false;

    msgBuffers.clear();
    lastSender.clear();
}

void UserData::ExitFromNetworkToMain()
{
    EnvMode = ENVMODE_TITLE;

    network_button->HideScreen();

    titel_button->ShowScreen();

    p_YW->GuiWinClose(&network_listvw);

    NC_STACK_button::WidgetState btnState;
    btnState.butID = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_MULTIPLAYER;
    btnState.state = 2;

    sub_bar_button->SetState(&btnState);

    btnState.butID = 1219;
    btnState.state = 2;
    sub_bar_button->SetState(&btnState);

    LeaveNetwork();
}
