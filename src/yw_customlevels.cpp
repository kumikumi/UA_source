#include <algorithm>

#include "includes.h"
#include "yw.h"
#include "yw_internal.h"
#include "font.h"
#include "button.h"
#include "log.h"
#include "utils.h"
#include "env.h"

// The shell's layout (yw.cpp)
extern int vertMenuSpace;
extern int buttonsSpace;
extern int scaledFontHeight;
extern int bottomButtonsY;
extern int button1LineWidth;

// Custom levels: level files of the player's own in the profile's levels
// folder, named by their identifiers (main_021_drak.ldf), written as the
// game's own levels are: put there, or saved from a replay on the replays
// page (yw_replays.cpp). The custom levels page lists them, with the map of
// the one chosen, and starts it: played as the faction it names, as --level
// plays it, or watched, as --host hosts it, when it names none.

// The map of the level chosen, as its debriefing starts
struct TLevelPreview
{
    TBriefengScreen Brf;
};

static const int CustomLevelsRows = 10;

// The page's buttons
enum
{
    CUSTOMLEVELS_TITLE = 1420,
    CUSTOMLEVELS_WHERE = 1421,
    CUSTOMLEVELS_REPLAYS = 1422,
    CUSTOMLEVELS_PLAY = 1423,
    CUSTOMLEVELS_DELETE = 1424,
    CUSTOMLEVELS_BACK = 1425,

    CUSTOMLEVELS_PLAY_UP = 1430,
    CUSTOMLEVELS_DELETE_UP = 1431,
    CUSTOMLEVELS_BACK_UP = 1432,
};

std::string UserData::CustomLevelsPath(const std::string &username)
{
    return fmt::sprintf("save:%s/levels", username);
}

std::string UserData::CustomLevelPath(const std::string &username, const std::string &identifier)
{
    return fmt::sprintf("%s/%s.ldf", CustomLevelsPath(username), identifier);
}

// The text of a file; empty when it can't be read
static std::string ReadFileText(const std::string &path)
{
    std::unique_ptr<FSMgr::FileHandle> file(uaOpenFileAlloc(path, "rb"));
    std::string text;
    char buf[4096];
    size_t got;

    while ( file && (got = file->read(buf, sizeof(buf))) > 0 )
        text.append(buf, got);

    return text;
}

// The profile's custom level of that identifier, to set up; one without a
// description when there's none. One made for network games says so in its
// file (network_rules).
World::Level NC_STACK_ypaworld::CustomLevel(const std::string &identifier) const
{
    World::Level level;

    if ( !_GameShell || !World::IsLevelIdentifier(identifier) )
        return level;

    level.Identifier = identifier;
    level.Description = ReadFileText(UserData::CustomLevelPath(_GameShell->UserName, identifier));
    level.Network = World::LevelSaysNetworkRules(level.Description);
    return level;
}


// The custom levels page

bool NC_STACK_ypaworld::CreateCustomLevelsControls()
{
    UserData *usr = _GameShell;

    int padX = _screenSize.x * 0.05;
    int listW = _screenSize.x * 0.52;
    int top = scaledFontHeight;
    int rowH = _fontH + vertMenuSpace;

    GuiList::tInit args;
    args.resizeable = false;
    args.numEntries = usr->customLevels.size();
    args.shownEntries = CustomLevelsRows;
    args.firstShownEntry = 0;
    args.selectedEntry = 0;
    args.maxShownEntries = CustomLevelsRows;
    args.withIcon = false;
    args.entryHeight = _fontH;
    args.entryWidth = listW;
    args.enabled = true;
    args.vborder = _fontBorderH;
    args.instantInput = false;
    args.keyboardInput = true;

    if ( !usr->customlevels_listvw.Init(this, args) )
    {
        ypa_log_out("Unable to create the custom levels list\n");
        return false;
    }

    usr->customlevels_listvw.x = padX;
    usr->customlevels_listvw.y = top + 4 * rowH;

    usr->customlevels_button = Nucleus::CInit<NC_STACK_button>( {
        {NC_STACK_button::BTN_ATT_X, (int32_t)0},
        {NC_STACK_button::BTN_ATT_Y, (int32_t)0},
        {NC_STACK_button::BTN_ATT_W, (int32_t)_screenSize.x},
        {NC_STACK_button::BTN_ATT_H, (int32_t)_screenSize.y}} );

    if ( !usr->customlevels_button )
    {
        ypa_log_out("Unable to create the custom levels page's buttons\n");
        return false;
    }

    NC_STACK_button::WidgetDesc btn;

    btn.tileset_down = 16;
    btn.tileset_up = 16;
    btn.tileset_disabled = 16;
    btn.button_type = NC_STACK_button::TYPE_CAPTION;
    btn.xpos = padX;
    btn.ypos = top;
    btn.width = listW;
    btn.caption = Locale::Text::Title(Locale::TITLE_CUSTOMLEVELS);
    btn.button_id = CUSTOMLEVELS_TITLE;
    btn.flags = NC_STACK_button::FLAG_TEXT;
    btn.txt_r = _iniColors[68].r;
    btn.txt_g = _iniColors[68].g;
    btn.txt_b = _iniColors[68].b;

    bool added = usr->customlevels_button->Add(&btn);

    // Where they come from, as the network page says what it lists, across
    // the page: the folder's name may be long
    btn.ypos = top + rowH;
    btn.width = _screenSize.x - 2 * padX;
    btn.caption = " ";
    btn.button_id = CUSTOMLEVELS_WHERE;
    btn.txt_r = _iniColors[60].r;
    btn.txt_g = _iniColors[60].g;
    btn.txt_b = _iniColors[60].b;

    added = added && usr->customlevels_button->Add(&btn);

    btn.ypos = top + 2 * rowH;
    btn.caption = Locale::Text::Title(Locale::TITLE_CUSTOMLEVELSREPLAYS);
    btn.button_id = CUSTOMLEVELS_REPLAYS;

    added = added && usr->customlevels_button->Add(&btn);

    // Play and Delete under the list, Back where the other pages have theirs
    int buttonsY = usr->customlevels_listvw.y + (CustomLevelsRows + 1) * _fontH + 2 * _fontBorderH + 2 * vertMenuSpace;
    int buttonW = (listW - buttonsSpace) / 2;

    btn.tileset_down = 19;
    btn.tileset_up = 18;
    btn.tileset_disabled = 30;
    btn.button_type = NC_STACK_button::TYPE_BUTTON;
    btn.xpos = padX;
    btn.ypos = buttonsY;
    btn.width = buttonW;
    btn.caption = Locale::Text::Title(Locale::TITLE_PLAY);
    btn.downCode = 1251;
    btn.pressedCode = 0;
    btn.upCode = CUSTOMLEVELS_PLAY_UP;
    btn.button_id = CUSTOMLEVELS_PLAY;
    btn.flags = NC_STACK_button::FLAG_BORDER | NC_STACK_button::FLAG_CENTER | NC_STACK_button::FLAG_TEXT;
    btn.txt_r = _iniColors[68].r;
    btn.txt_g = _iniColors[68].g;
    btn.txt_b = _iniColors[68].b;

    added = added && usr->customlevels_button->Add(&btn);

    btn.xpos = padX + buttonW + buttonsSpace;
    btn.caption = Locale::Text::Dialogs(Locale::DLG_P_DELETE);
    btn.upCode = CUSTOMLEVELS_DELETE_UP;
    btn.button_id = CUSTOMLEVELS_DELETE;

    added = added && usr->customlevels_button->Add(&btn);

    btn.xpos = padX;
    btn.ypos = top + bottomButtonsY;
    btn.width = button1LineWidth;
    btn.caption = Locale::Text::Advanced(Locale::ADV_BACK);
    btn.upCode = CUSTOMLEVELS_BACK_UP;
    btn.button_id = CUSTOMLEVELS_BACK;

    added = added && usr->customlevels_button->Add(&btn);

    if ( !added )
    {
        ypa_log_out("Unable to add the custom levels page's buttons\n");
        return false;
    }

    // The map, right of the list, down to Back
    usr->customLevelsMapArea = Common::Rect(padX + listW + padX / 2, usr->customlevels_listvw.y,
                                            _screenSize.x - padX, top + bottomButtonsY - vertMenuSpace);

    usr->customlevels_button->HideScreen();
    return true;
}

void NC_STACK_ypaworld::DeleteCustomLevelsControls()
{
    UserData *usr = _GameShell;

    usr->FreeCustomLevelPreview();

    if ( usr->customlevels_button )
    {
        if ( usr->customlevels_listvw.IsOpen() )
            GuiWinClose( &usr->customlevels_listvw );
        usr->customlevels_listvw.Free();

        usr->customlevels_button->HideScreen();
        usr->customlevels_button->Delete();
        usr->customlevels_button = NULL;
    }
}

// The folder of the profile's custom levels as the player finds it, from
// the game's folder
std::string UserData::CustomLevelsFolder() const
{
    std::string profile = Common::Env.ApplyPrefix(fmt::sprintf("save:%s", UserName));
    FSMgr::iNode *node = FSMgr::iDir::findNode(profile);
    std::string path = node ? node->getPath() : profile;

    std::replace(path.begin(), path.end(), '\\', '/');

    if ( path.compare(0, 2, "./") == 0 )
        path.erase(0, 2);

    return path + "/levels";
}

// The profile's custom levels, by their names. Files that aren't named as
// levels are, or are named as one of the game's own levels, aren't any.
std::vector<TCustomLevelFile> UserData::ReadCustomLevels()
{
    std::vector<TCustomLevelFile> levels;
    std::string dir = CustomLevelsPath(UserName);

    // As the folder is now: levels may have been put there since the game
    // started, or taken away
    uaRescanDir(dir);

    FSMgr::DirIter it = uaOpenDir(dir);
    FSMgr::iNode *node;

    while ( it && it.getNext(&node) )
    {
        std::string name = node->getName();

        if ( node->getType() != FSMgr::iNode::NTYPE_FILE || name.size() < 5 ||
             StriCmp(name.substr(name.size() - 4), ".ldf") )
            continue;

        std::string identifier = name.substr(0, name.size() - 4);
        std::transform(identifier.begin(), identifier.end(), identifier.begin(), [](unsigned char c) { return std::tolower(c); });

        if ( !World::IsLevelIdentifier(identifier) )
        {
            ypa_log_out("Custom level %s/%s: not named as a level is\n", dir.c_str(), name.c_str());
            continue;
        }

        if ( p_YW->FindLevel(identifier) )
        {
            ypa_log_out("Custom level %s/%s: named as one of the game's own levels\n", dir.c_str(), name.c_str());
            continue;
        }

        TCustomLevelFile level;
        level.Level = p_YW->CustomLevel(identifier);

        TLevelDescription header;

        if ( !p_YW->ParseLevelHeader(&header, level.Level) )
        {
            ypa_log_out("Custom level %s/%s can't be read\n", dir.c_str(), name.c_str());
            continue;
        }

        level.Title = p_YW->LevelName(level.Level);
        level.MapSize = header.MapSize;
        level.Faction = p_YW->LevelPlayerFaction(level.Level);
        levels.push_back(level);
    }

    std::sort(levels.begin(), levels.end(),
              [](const TCustomLevelFile &a, const TCustomLevelFile &b) { return a.Level.Identifier < b.Level.Identifier; });

    return levels;
}

// The page's list of them
void UserData::FindCustomLevels()
{
    customLevels = ReadCustomLevels();

    customLevelsSelected = std::min(customLevelsSelected, (int)customLevels.size() - 1);
    customLevelsSelected = std::max(customLevelsSelected, 0);

    customlevels_listvw.numEntries = customLevels.size();
    customlevels_listvw.selectedEntry = customLevelsSelected;
    customlevels_listvw.PosOnSelected(customLevelsSelected);
}

void UserData::ShowCustomLevels()
{
    titel_button->HideScreen();
    sub_bar_button->HideScreen();
    customlevels_button->ShowScreen();

    EnvMode = ENVMODE_CUSTOMLEVELS;

    // There to be found, to put levels in
    std::string dir = CustomLevelsPath(UserName);

    if ( !uaFileExist(dir) )
        uaCreateDir(dir);

    customlevels_button->SetText(CUSTOMLEVELS_WHERE, fmt::sprintf(Locale::Text::Title(Locale::TITLE_CUSTOMLEVELSWHERE), CustomLevelsFolder()));

    FindCustomLevels();

    p_YW->GuiWinClose( &customlevels_listvw );
    p_YW->GuiWinOpen( &customlevels_listvw );
}

void UserData::CloseCustomLevels()
{
    FreeCustomLevelPreview();

    customlevels_button->HideScreen();
    p_YW->GuiWinClose( &customlevels_listvw );

    titel_button->ShowScreen();
    EnvMode = ENVMODE_TITLE;
}

// Play: as the file is now, the faction the level names played, or the
// level watched, a server of this machine's hosting it
void UserData::PlaySelectedCustomLevel()
{
    if ( customLevelsSelected < 0 || customLevelsSelected >= (int)customLevels.size() )
        return;

    World::Level level = p_YW->CustomLevel(customLevels[customLevelsSelected].Level.Identifier);
    TLevelDescription header;

    if ( !p_YW->ParseLevelHeader(&header, level) )
    {
        ShowConfirmDialog(4, Locale::Text::Title(Locale::TITLE_CANTSTARTLEVEL), "", 1);
        FindCustomLevels();
        return;
    }

    if ( p_YW->LevelPlayerFaction(level) )
    {
        customLevel = level;
        envAction.action = EnvAction::ACTION_PLAY_CUSTOM;
        return;
    }

    FreeCustomLevelPreview();
    customlevels_button->HideScreen();
    p_YW->GuiWinClose( &customlevels_listvw );

    netFromCustomLevels = true;

    if ( !StartNetworkGame(level.Identifier, netPort, std::string(), std::string(), 0) )
    {
        // Back here, with what went wrong
        LeaveNetwork();
        network_button->HideScreen();
        p_YW->GuiWinClose( &network_listvw );

        netFromCustomLevels = false;
        ShowCustomLevels();
    }
}

// Back on the page after a custom level, the debriefing of one won too
void UserData::BackToCustomLevels()
{
    PlayingCustomLevel = false;
    ShowCustomLevels();
}

void UserData::DeleteSelectedCustomLevel()
{
    if ( customLevelsSelected < 0 || customLevelsSelected >= (int)customLevels.size() )
        return;

    FreeCustomLevelPreview();

    std::string path = CustomLevelPath(UserName, customLevels[customLevelsSelected].Level.Identifier);

    if ( !uaDeleteFile(path) )
        ypa_log_out("Could not delete the custom level %s\n", path.c_str());

    FindCustomLevels();
}

void UserData::FreeCustomLevelPreview()
{
    delete customLevelPreview;
    customLevelPreview = NULL;
    customLevelPreviewOf.clear();
}

// The map of the level chosen, made when it's chosen: once, made or not
void UserData::LoadCustomLevelPreview()
{
    if ( customLevelsSelected < 0 || customLevelsSelected >= (int)customLevels.size() )
    {
        FreeCustomLevelPreview();
        return;
    }

    const TCustomLevelFile &level = customLevels[customLevelsSelected];

    if ( customLevelPreviewOf == level.Level.Identifier )
        return;

    FreeCustomLevelPreview();

    customLevelPreviewOf = level.Level.Identifier;
    customLevelPreview = new TLevelPreview;

    if ( !p_YW->LoadMapPreview(&customLevelPreview->Brf, level.Level, customLevelsMapArea) )
    {
        ypa_log_out("No map of the custom level %s\n", level.Level.Identifier.c_str());
        delete customLevelPreview;
        customLevelPreview = NULL;
    }
}

void UserData::CustomLevelsUiHandleInput()
{
    if ( Input->KbdLastHit == Input::KC_ESCAPE || Input->HotKeyID == 24 )
    {
        CloseCustomLevels();
        return;
    }

    if ( Input->KbdLastHit == Input::KC_RETURN )
    {
        PlaySelectedCustomLevel();

        if ( EnvMode != ENVMODE_CUSTOMLEVELS )
            return;
    }

    NC_STACK_button::ResCode r = customlevels_button->ProcessWidgetsEvents(Input);

    if ( r )
    {
        if ( r.btn )
            ShowToolTip(r.btn);

        switch ( r.code )
        {
        case CUSTOMLEVELS_PLAY_UP:
            PlaySelectedCustomLevel();

            if ( EnvMode != ENVMODE_CUSTOMLEVELS )
                return;
            break;

        case CUSTOMLEVELS_DELETE_UP:
            if ( !customLevels.empty() )
                ShowConfirmDialog(CONFIRM_DELETE_LEVEL, Locale::Text::Title(Locale::TITLE_RLYDELETELEVEL), "", 0);
            break;

        case CUSTOMLEVELS_BACK_UP:
            CloseCustomLevels();
            return;

        default:
            break;
        }
    }

    customlevels_listvw.InputHandle(p_YW, Input);

    if ( (customlevels_listvw.listFlags & GuiList::GLIST_FLAG_IN_SELECT) ||
         Input->KbdLastHit == Input::KC_UP || Input->KbdLastHit == Input::KC_DOWN )
        customLevelsSelected = std::max(0, std::min((int)customlevels_listvw.selectedEntry, (int)customLevels.size() - 1));

    customlevels_listvw.Formate(p_YW);

    NC_STACK_button::WidgetState state;
    state.state = 0;

    for ( int id : {CUSTOMLEVELS_PLAY, CUSTOMLEVELS_DELETE} )
    {
        state.butID = id;

        if ( customLevels.empty() )
            customlevels_button->Disable(&state);
        else
            customlevels_button->Enable(&state);
    }

    LoadCustomLevelPreview();
}

static void DrawCustomLevelsList(NC_STACK_ypaworld *yw, UserData *usr)
{
    GuiList &list = usr->customlevels_listvw;

    list.itemBlock.clear();
    list.SetRect(yw, -2, -2);
    list.ItemsPreLayout(yw, &list.itemBlock, 0, "uvw");

    int rowWidth = list.entryWidth - 2 * yw->_fontBorderW;
    int index = 0;

    for ( const TCustomLevelFile &level : usr->customLevels )
    {
        if ( index >= list.firstShownEntries && index < list.firstShownEntries + list.shownEntries )
        {
            bool selected = index == usr->customLevelsSelected;
            int fontId = selected ? 9 : 0;
            int fill = selected ? 99 : 102;

            FontUA::ColumnItem columns[4];
            const char *texts[4];

            // Its name, its title, its size in sectors, its border too, and
            // whom the player plays, or that it's watched
            std::string size = fmt::sprintf("%dx%d", level.MapSize.x, level.MapSize.y);
            std::string plays = level.Faction ? usr->LobbyFactionName(level.Faction) : Locale::Text::Netdlg(Locale::NETDLG_WATCH);
            texts[0] = level.Level.Identifier.c_str();
            texts[1] = level.Title.c_str();
            texts[2] = size.c_str();
            texts[3] = plays.c_str();

            const float widths[4] = {0.36, 0.30, 0.12, 0.22};
            const int16_t flags[4] = {0x20 | 4 | 1, 0x20 | 4, 0x20 | 8, 0x20 | 8 | 2};

            for (int i = 0; i < 4; i++)
            {
                columns[i].txt = texts[i];
                columns[i].fontID = fontId;
                columns[i].spaceChar = fill;
                columns[i].width = rowWidth * widths[i];
                columns[i].prefixChar = selected ? 98 : 102;
                columns[i].postfixChar = selected ? 100 : 102;
                columns[i].flags = flags[i];
            }

            columns[3].width = rowWidth - columns[0].width - columns[1].width - columns[2].width;

            const SDL_Color &color = yw->_iniColors[selected ? 62 : 61];

            FontUA::select_tileset(&list.itemBlock, 0);
            FontUA::store_u8(&list.itemBlock, 123);
            FontUA::set_txtColor(&list.itemBlock, color.r, color.g, color.b);
            FormateColumnItem(yw, &list.itemBlock, 4, columns);
            FontUA::select_tileset(&list.itemBlock, 0);
            FontUA::store_u8(&list.itemBlock, 125);
            FontUA::next_line(&list.itemBlock);
        }

        index++;
    }

    if ( index < CustomLevelsRows )
    {
        list.shownEntries = index;

        for (int i = index; i < CustomLevelsRows; i++)
            FormatListItem(yw, &list, &list.itemBlock, (i == 0) ? Locale::Text::Title(Locale::TITLE_NOCUSTOMLEVELS) : " ");
    }

    list.numEntries = index;
    list.ItemsPostLayout(yw, &list.itemBlock, 0, "xyz");

    FontUA::set_end(&list.itemBlock);

    GFX::Engine.ProcessDrawSeq(list.cmdCommands, &list.cmdInclude);
}

// The map of the level chosen, with whose sectors are whose as it starts
static void DrawCustomLevelPreview(NC_STACK_ypaworld *yw, UserData *usr)
{
    if ( !usr->customLevelPreview )
        return;

    TBriefengScreen &brf = usr->customLevelPreview->Brf;

    GFX::Engine.DrawClippedBitmapNormalized(&brf.MapBlitParams);
    yw_DebriefRenderSectorsOwners(yw, &brf);
}

void DrawCustomLevelsPage(NC_STACK_ypaworld *yw, UserData *usr)
{
    usr->customlevels_button->Draw();
    DrawCustomLevelsList(yw, usr);
    DrawCustomLevelPreview(yw, usr);
}
