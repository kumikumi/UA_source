#include <inttypes.h>
#include <string.h>
#include <algorithm>

#include "includes.h"
#include "yw.h"
#include "net/client.h"
#include "net/lan.h"
#include "yw_internal.h"
#include "font.h"
#include "button.h"


#include <math.h>

#include "env.h"
#include "system/movie.h"
#include "system/inivals.h"
#include "loaders.h"
#include "obj3d.h"

extern int vertMenuSpace;
extern int videoMenuRowWidth;
extern int menuListWidth;
extern int buttonsSpace;

extern int netMenuWidth;
extern int subBarButtonWidth;
extern int bottomButtonsY;
extern int button1LineWidth;
extern int bottomSecondBtnPosX;
extern int bottomThirdBtnPosX;

// The longest call sign, as the network game keeps it; lobby message; and
// server address
static const size_t CallsignMaxSize = 20;
static const size_t ChatMaxSize = 38;
static const size_t AddressMaxSize = 63;

// Whether a byte of UTF-8 text continues a character, and how many bytes the
// character a byte starts has
static bool ContinuesCharacter(uint8_t c)
{
    return (c & 0xC0) == 0x80;
}

static int CharacterSize(uint8_t c)
{
    if ( c >= 0xF0 )
        return 4;
    if ( c >= 0xE0 )
        return 3;
    if ( c >= 0xC0 )
        return 2;
    return 1;
}

// Where the character before a place in the text starts, and where the one
// after it ends
static int CharacterBefore(const std::string &text, int at)
{
    if ( at <= 0 )
        return 0;

    at--;

    while ( at > 0 && ContinuesCharacter(text[at]) )
        at--;

    return at;
}

static int CharacterAfter(const std::string &text, int at)
{
    if ( at >= (int)text.size() )
        return text.size();

    at++;

    while ( at < (int)text.size() && ContinuesCharacter(text[at]) )
        at++;

    return at;
}

// A line typed on the network screens: characters at the cursor, which the
// arrows move, Backspace and Delete taking them out. The text is UTF-8, which
// comes a byte a frame: a character of several bytes goes in whole or not at
// all, and is moved over and taken out whole.
static void EditTypedText(TInputState *input, std::string &text, int16_t &cursor, size_t maxSize)
{
    cursor = std::max(0, std::min((int)cursor, (int)text.size()));

    uint8_t c = input->chr;

    if ( c > ' ' && c != '*' )
    {
        bool fits;

        if ( ContinuesCharacter(c) )
        {
            // Only into the character before the cursor, while it lacks some
            int start = CharacterBefore(text, cursor);
            fits = cursor > 0 && !ContinuesCharacter(text[start]) && CharacterSize(text[start]) > cursor - start;
        }
        else
        {
            fits = text.size() + CharacterSize(c) <= maxSize;
        }

        if ( fits )
        {
            text.insert(cursor, 1, (char)c);
            cursor++;
        }
    }

    if ( input->KbdLastHit == Input::KC_BACKSPACE && cursor > 0 )
    {
        int start = CharacterBefore(text, cursor);
        text.erase(start, cursor - start);
        cursor = start;
    }
    else if ( input->KbdLastHit == Input::KC_LEFT )
    {
        cursor = CharacterBefore(text, cursor);
    }
    else if ( input->KbdLastHit == Input::KC_RIGHT )
    {
        cursor = CharacterAfter(text, cursor);
    }
    else if ( input->KbdLastHit == Input::KC_DELETE && cursor < (int)text.size() )
    {
        text.erase(cursor, CharacterAfter(text, cursor) - cursor);
    }
}

// The line as it shows, its cursor in it
static std::string WithCursor(std::string text, int cursor, char mark = '_')
{
    text.insert(std::max(0, std::min(cursor, (int)text.size())), 1, mark);
    return text;
}

// Ctrl+V in the box asking for an address: the clipboard's text, when it's
// one word, as an address is; joining finds out whether it is one
static void PasteAddress(std::string &text, int16_t &cursor)
{
    char *clipboard = SDL_GetClipboardText();

    if ( !clipboard )
        return;

    std::string address = clipboard;
    SDL_free(clipboard);

    address.erase(0, address.find_first_not_of(" \t\r\n"));
    address.erase(address.find_last_not_of(" \t\r\n") + 1);

    if ( !address.empty() && address.size() <= AddressMaxSize && address.find_first_of(" \t\r\n") == std::string::npos )
    {
        text = address;
        cursor = text.size();
    }
}

void RenderBriefingVehicle(NC_STACK_ypaworld *yw, bool clockwise, int rot, vec3d *pos, baseRender_msg *arg)
{
    //brf_obj *brobj = &yw->brief.brf_objs + obj_id; // Only one object

    NC_STACK_base *model_base = yw->_vhclModels.at( yw->_vhclProtos[ yw->_briefScreen.ViewingObject.ID ].vp_normal );
    
    model_base->SetVizLimit(16000);
    model_base->SetFadeLength(100);

    model_base->SetPosition(*pos);

    if (clockwise)
    {
        yw->_briefScreen.ViewingObjectAngle += (arg->frameTime / 5);
        if ( yw->_briefScreen.ViewingObjectAngle >= 360 )
            yw->_briefScreen.ViewingObjectAngle -= 360;
    }
    else
    {
        yw->_briefScreen.ViewingObjectAngle -= (arg->frameTime / 5);
        if ( yw->_briefScreen.ViewingObjectAngle < 0 )
            yw->_briefScreen.ViewingObjectAngle += 360;
    }

    model_base->SetEulerRotation( rot + 10, yw->_briefScreen.ViewingObjectAngle, 0);
    //printf("Try DRAW %d\n", (int)model_base);
    
    NC_STACK_base::CheckOpts(&yw->_briefScreen.ViewingObject.VP, model_base);
    
    model_base->Render(arg, yw->_briefScreen.ViewingObject.VP); //Draw vehicle
}

void RenderBriefingSector(NC_STACK_ypaworld *yw, bool clockwise, int rot, vec3d *pos, baseRender_msg *arg)
{
    TSectorDesc *scType = &yw->_secTypeArray[yw->_briefScreen.ViewingObject.ID];

    NC_STACK_base *pivot = yw->_vhclModels.at(0);

    if (clockwise)
    {
        yw->_briefScreen.ViewingObjectAngle += (arg->frameTime / 5);
        if ( yw->_briefScreen.ViewingObjectAngle >= 360 )
            yw->_briefScreen.ViewingObjectAngle -= 360;
    }
    else
    {
        yw->_briefScreen.ViewingObjectAngle -= (arg->frameTime / 5);
        if ( yw->_briefScreen.ViewingObjectAngle < 0 )
            yw->_briefScreen.ViewingObjectAngle += 360;
    }

    pivot->SetEulerRotation(rot + 10, yw->_briefScreen.ViewingObjectAngle, 0);

    int first;
    int demens;

    if ( scType->SectorType == 1 )
    {
        first = 0;
        demens = 1;
    }
    else
    {
        first = -1;
        demens = 3;
    }

    int offsetZ = first;
    for (int y = 0; y < demens; y++)
    {
        int offsetX = first;
        for (int x = 0; x < demens; x++)
        {
            vec3d inSectorPos = vec3d(offsetX, 0.0, offsetZ) * 300.0;

            NC_STACK_base *lego = yw->_legoArray[ scType->SubSectors.At(x, y)->HPModels[0] ].Base;
            lego->SetStatic(false);
            lego->SetVizLimit(16000);
            lego->SetFadeLength(100);

            lego->SetEulerRotation(rot + 10, yw->_briefScreen.ViewingObjectAngle, 0);
            lego->SetPosition( *pos + pivot->TForm().SclRot.Transform( inSectorPos ) );
            
            NC_STACK_base::CheckOpts(&yw->_briefScreen.ViewingObject.VP, lego);
            
            lego->Render(arg, yw->_briefScreen.ViewingObject.VP);
            
            offsetX++;
        }
        offsetZ++;
    }
}

void RenderBriefingObject(NC_STACK_ypaworld *yw, TBriefengScreen *brf, TInputState *struc, int elapsed)
{
    brf->ObjRenderParams.frameTime = struc->Period;
    brf->ObjRenderParams.globTime = brf->CurrTime;

    // The camera lives only for this call, so the view point is put back
    // after drawing. Left set, the mission's first simulation step would read
    // it once it is gone.
    TF::TForm3D *prevView = TF::Engine.GetViewPoint();

    TF::TForm3D camera;
    camera.Scale = vec3d(1.0, 1.0, 1.0);
    camera.SclRot = mat3x3::Ident();

    TF::Engine.SetViewPoint(&camera);
    camera.CalcGlobal();

    vec3d pos;

    if ( brf->ViewingObject ) // Not none
    {
        pos.x = (brf->ViewingObjectRect.right + brf->ViewingObjectRect.left) / 2.0;
        pos.y = (brf->ViewingObjectRect.bottom + brf->ViewingObjectRect.top) / 2.0;

        float startDist;
        float endDist;
        float dist;
        int rot;

        if ( brf->ViewingObject.ObjType == TBriefObject::TYPE_SECTOR )
        {
            startDist = 9600.0;
            endDist = 3600.0;
        }
        else if ( brf->ViewingObject.ObjType == TBriefObject::TYPE_VEHICLE )
        {
            float radius = yw->_vhclProtos[brf->ViewingObject.ID].radius;

            endDist = radius * 7.0;
            startDist = radius * 32.0;
        }

        if ( elapsed >= 500 )
        {
            dist = endDist;
            rot = 0;
        }
        else
        {
            dist = startDist + (endDist - startDist) * elapsed / 500.0;
            rot = -90 * elapsed / 500 + 90;
        }

        pos.z = dist;
        pos.y = pos.y * dist;
        pos.x = pos.x * dist;

        if ( brf->ViewingObject.ObjType == TBriefObject::TYPE_SECTOR )
        {
            RenderBriefingSector(yw, true, rot, &pos, &brf->ObjRenderParams);
        }
        else if ( brf->ViewingObject.ObjType == TBriefObject::TYPE_VEHICLE )
        {
            RenderBriefingVehicle(yw, true, rot, &pos, &brf->ObjRenderParams);
        }
    }

    TF::Engine.SetViewPoint(prevView);
}

void ypaworld_func158__DrawVehicle(NC_STACK_ypaworld *yw, TBriefengScreen *brf, TInputState *struc)
{
    GFX::Engine.SetFBOBlending(1);
    GFX::Engine.BeginScene();

    brf->ObjRenderParams.frameTime = 1;
    brf->ObjRenderParams.globTime = 1;
    brf->ObjRenderParams.adeCount = 0;
    brf->ObjRenderParams.minZ = 17.0;
    brf->ObjRenderParams.maxZ = 32000.0;
    brf->ObjRenderParams.flags = 0;

    if ( brf->ViewingObject ) // Not none
    {
        int elapsed = brf->CurrTime - brf->ViewingObjectStartTime;
        if ( elapsed > 50 )
            RenderBriefingObject(yw, brf, struc, elapsed - 50);
    }
    
    GFX::Engine.Rasterize();

    GFX::Engine.EndScene();
    GFX::Engine.SetFBOBlending(0);
}



void yw_draw_input_list(NC_STACK_ypaworld *yw, UserData *usr)
{
    usr->input_listview.SetRect(yw, -2, -2);
    GFX::Engine.GetTileset(0);
    
    usr->input_listview.itemBlock.clear();

    usr->input_listview.ItemsPreLayout(yw, &usr->input_listview.itemBlock, 0, "uvw");

    for (int i = 1; i <= usr->input_listview.shownEntries; i++ )
    {
        int inputId = i + usr->input_listview.firstShownEntries;
        if ( !usr->InputConfigTitle[inputId].empty() )
        {
            FontUA::ColumnItem columns[2];

            int spaceChar;
            int postfixChar;
            int fontId;
            int prefixChar;

            if ( inputId == usr->inpListActiveElement )
            {
                prefixChar = 98;
                postfixChar = 100;
                fontId = 9;
                spaceChar = 99;
            }
            else
            {
                prefixChar = 102;
                postfixChar = 102;
                fontId = 0;
                spaceChar = 102;
            }

            int rowWidth = usr->input_listview.entryWidth - 2 * usr->p_YW->_fontBorderW + 1;

            std::string keyText;

            if ( usr->InputConfig[ inputId ].Type == World::INPUT_BIND_TYPE_SLIDER )
            {
                std::string negKeyName, posKeyName;
                if ( usr->InputConfig[ inputId ].NKeyCode )
                    negKeyName = Input::Engine.KeyTitle.at( usr->InputConfig[ inputId ].NKeyCode );
                else
                    negKeyName = "-";

                if ( usr->InputConfig[ inputId ].PKeyCode )
                    posKeyName = Input::Engine.KeyTitle.at( usr->InputConfig[ inputId ].PKeyCode );
                else
                    posKeyName = "-";

                if ( usr->InputConfig[ inputId ].SetFlags & UserData::TInputConf::IF_FIRST )
                    posKeyName = Locale::Text::Dialogs(Locale::DLG_I_UNK);

                if ( usr->InputConfig[ inputId ].SetFlags & UserData::TInputConf::IF_SECOND )
                    negKeyName = Locale::Text::Dialogs(Locale::DLG_I_UNK);

                keyText = fmt::sprintf("%s/%s", negKeyName, posKeyName);
            }
            else
            {
                if ( usr->InputConfig[ inputId ].PKeyCode )
                    keyText = Input::Engine.KeyTitle.at( usr->InputConfig[ inputId ].PKeyCode );
                else
                    keyText = "-";

                if ( usr->InputConfig[ inputId ].SetFlags & UserData::TInputConf::IF_FIRST )
                    keyText = Locale::Text::Dialogs(Locale::DLG_I_UNK);
            }

            columns[0].txt = usr->InputConfigTitle[inputId];
            columns[0].width = rowWidth * 0.68;
            columns[0].fontID = fontId;
            columns[0].spaceChar = spaceChar;
            columns[0].prefixChar = prefixChar;
            columns[0].postfixChar = 0;
            columns[0].flags = 37;

            columns[1].txt = keyText;
            columns[1].width = rowWidth - rowWidth * 0.68;
            columns[1].fontID = fontId;
            columns[1].spaceChar = spaceChar;
            columns[1].prefixChar = 0;
            columns[1].postfixChar = postfixChar;
            columns[1].flags = 38;

            FontUA::select_tileset(&usr->input_listview.itemBlock, 0);
            FontUA::store_s8(&usr->input_listview.itemBlock, '{'); // Left wnd border

            if ( inputId == usr->inpListActiveElement )
            {
                FontUA::set_txtColor(&usr->input_listview.itemBlock, usr->p_YW->_iniColors[62].r, usr->p_YW->_iniColors[62].g, usr->p_YW->_iniColors[62].b);
            }
            else
            {
                FontUA::set_txtColor(&usr->input_listview.itemBlock, usr->p_YW->_iniColors[61].r, usr->p_YW->_iniColors[61].g, usr->p_YW->_iniColors[61].b);
            }

            FormateColumnItem(yw, &usr->input_listview.itemBlock, 2, columns);

            FontUA::select_tileset(&usr->input_listview.itemBlock, 0);
            FontUA::store_s8(&usr->input_listview.itemBlock, '}'); // Right wnd border
            FontUA::next_line(&usr->input_listview.itemBlock);
        }
    }
    usr->input_listview.ItemsPostLayout(yw, &usr->input_listview.itemBlock, 0, "xyz");
    FontUA::set_end(&usr->input_listview.itemBlock);

    GFX::Engine.ProcessDrawSeq(usr->input_listview.cmdCommands, &usr->input_listview.cmdInclude);
}


void NC_STACK_ypaworld::LoadKeyNames()
{
    for (std::string &a: Input::Engine.KeyTitle)
        a.clear();

    Input::Engine.KeyTitle[Input::KC_NONE]       = "*"; // Locale::Text::GetKeyNameString(Locale::KEYNAME_NOP);
    Input::Engine.KeyTitle[Input::KC_ESCAPE]     = Locale::Text::KeyName(Locale::KEYNAME_ESC);
    Input::Engine.KeyTitle[Input::KC_SPACE]      = Locale::Text::KeyName(Locale::KEYNAME_SPACE);
    Input::Engine.KeyTitle[Input::KC_UP]         = Locale::Text::KeyName(Locale::KEYNAME_UP);
    Input::Engine.KeyTitle[Input::KC_DOWN]       = Locale::Text::KeyName(Locale::KEYNAME_DOWN);
    Input::Engine.KeyTitle[Input::KC_LEFT]       = Locale::Text::KeyName(Locale::KEYNAME_LEFT);
    Input::Engine.KeyTitle[Input::KC_RIGHT]      = Locale::Text::KeyName(Locale::KEYNAME_RIGHT);
    Input::Engine.KeyTitle[Input::KC_F1]         = Locale::Text::KeyName(Locale::KEYNAME_F1);
    Input::Engine.KeyTitle[Input::KC_F2]         = Locale::Text::KeyName(Locale::KEYNAME_F2);
    Input::Engine.KeyTitle[Input::KC_F3]         = Locale::Text::KeyName(Locale::KEYNAME_F3);
    Input::Engine.KeyTitle[Input::KC_F4]         = Locale::Text::KeyName(Locale::KEYNAME_F4);
    Input::Engine.KeyTitle[Input::KC_F5]         = Locale::Text::KeyName(Locale::KEYNAME_F5);
    Input::Engine.KeyTitle[Input::KC_F6]         = Locale::Text::KeyName(Locale::KEYNAME_F6);
    Input::Engine.KeyTitle[Input::KC_F7]         = Locale::Text::KeyName(Locale::KEYNAME_F7);
    Input::Engine.KeyTitle[Input::KC_F8]         = Locale::Text::KeyName(Locale::KEYNAME_F8);
    Input::Engine.KeyTitle[Input::KC_F9]         = Locale::Text::KeyName(Locale::KEYNAME_F9);
    Input::Engine.KeyTitle[Input::KC_F10]        = Locale::Text::KeyName(Locale::KEYNAME_F10);
    Input::Engine.KeyTitle[Input::KC_F11]        = Locale::Text::KeyName(Locale::KEYNAME_F11);
    Input::Engine.KeyTitle[Input::KC_F12]        = Locale::Text::KeyName(Locale::KEYNAME_F12);
    Input::Engine.KeyTitle[Input::KC_BACKSPACE]  = Locale::Text::KeyName(Locale::KEYNAME_BACK);
    Input::Engine.KeyTitle[Input::KC_TAB]        = Locale::Text::KeyName(Locale::KEYNAME_TAB);
    Input::Engine.KeyTitle[Input::KC_CLEAR]      = Locale::Text::KeyName(Locale::KEYNAME_CLEAR);
    Input::Engine.KeyTitle[Input::KC_RETURN]     = Locale::Text::KeyName(Locale::KEYNAME_RETURN);
    Input::Engine.KeyTitle[Input::KC_CTRL]       = Locale::Text::KeyName(Locale::KEYNAME_CTRL);
    Input::Engine.KeyTitle[Input::KC_SHIFT]      = Locale::Text::KeyName(Locale::KEYNAME_SHIFT);
    Input::Engine.KeyTitle[Input::KC_ALT]        = Locale::Text::KeyName(Locale::KEYNAME_ALT);
    Input::Engine.KeyTitle[Input::KC_PAUSE]      = Locale::Text::KeyName(Locale::KEYNAME_PAUSE);
    Input::Engine.KeyTitle[Input::KC_PGUP]       = Locale::Text::KeyName(Locale::KEYNAME_PGUP);
    Input::Engine.KeyTitle[Input::KC_PGDOWN]     = Locale::Text::KeyName(Locale::KEYNAME_PGDOWN);
    Input::Engine.KeyTitle[Input::KC_END]        = Locale::Text::KeyName(Locale::KEYNAME_END);
    Input::Engine.KeyTitle[Input::KC_HOME]       = Locale::Text::KeyName(Locale::KEYNAME_HOME);
    Input::Engine.KeyTitle[Input::KC_SELECT]     = Locale::Text::KeyName(Locale::KEYNAME_SELECT);
    Input::Engine.KeyTitle[Input::KC_EXECUTE]    = Locale::Text::KeyName(Locale::KEYNAME_EXEC);
    Input::Engine.KeyTitle[Input::KC_SNAPSHOT]   = Locale::Text::KeyName(Locale::KEYNAME_PRINT);
    Input::Engine.KeyTitle[Input::KC_INSERT]     = Locale::Text::KeyName(Locale::KEYNAME_INS);
    Input::Engine.KeyTitle[Input::KC_DELETE]     = Locale::Text::KeyName(Locale::KEYNAME_DEL);
    Input::Engine.KeyTitle[Input::KC_HELP]       = Locale::Text::KeyName(Locale::KEYNAME_HELP);
    Input::Engine.KeyTitle[Input::KC_1]          = Locale::Text::KeyName(Locale::KEYNAME_1);
    Input::Engine.KeyTitle[Input::KC_2]          = Locale::Text::KeyName(Locale::KEYNAME_2);
    Input::Engine.KeyTitle[Input::KC_3]          = Locale::Text::KeyName(Locale::KEYNAME_3);
    Input::Engine.KeyTitle[Input::KC_4]          = Locale::Text::KeyName(Locale::KEYNAME_4);
    Input::Engine.KeyTitle[Input::KC_5]          = Locale::Text::KeyName(Locale::KEYNAME_5);
    Input::Engine.KeyTitle[Input::KC_6]          = Locale::Text::KeyName(Locale::KEYNAME_6);
    Input::Engine.KeyTitle[Input::KC_7]          = Locale::Text::KeyName(Locale::KEYNAME_7);
    Input::Engine.KeyTitle[Input::KC_8]          = Locale::Text::KeyName(Locale::KEYNAME_8);
    Input::Engine.KeyTitle[Input::KC_9]          = Locale::Text::KeyName(Locale::KEYNAME_9);
    Input::Engine.KeyTitle[Input::KC_0]          = Locale::Text::KeyName(Locale::KEYNAME_0);
    Input::Engine.KeyTitle[Input::KC_A]          = Locale::Text::KeyName(Locale::KEYNAME_A);
    Input::Engine.KeyTitle[Input::KC_B]          = Locale::Text::KeyName(Locale::KEYNAME_B);
    Input::Engine.KeyTitle[Input::KC_C]          = Locale::Text::KeyName(Locale::KEYNAME_C);
    Input::Engine.KeyTitle[Input::KC_D]          = Locale::Text::KeyName(Locale::KEYNAME_D);
    Input::Engine.KeyTitle[Input::KC_E]          = Locale::Text::KeyName(Locale::KEYNAME_E);
    Input::Engine.KeyTitle[Input::KC_F]          = Locale::Text::KeyName(Locale::KEYNAME_F);
    Input::Engine.KeyTitle[Input::KC_G]          = Locale::Text::KeyName(Locale::KEYNAME_G);
    Input::Engine.KeyTitle[Input::KC_H]          = Locale::Text::KeyName(Locale::KEYNAME_H);
    Input::Engine.KeyTitle[Input::KC_I]          = Locale::Text::KeyName(Locale::KEYNAME_I);
    Input::Engine.KeyTitle[Input::KC_J]          = Locale::Text::KeyName(Locale::KEYNAME_J);
    Input::Engine.KeyTitle[Input::KC_K]          = Locale::Text::KeyName(Locale::KEYNAME_K);
    Input::Engine.KeyTitle[Input::KC_L]          = Locale::Text::KeyName(Locale::KEYNAME_L);
    Input::Engine.KeyTitle[Input::KC_M]          = Locale::Text::KeyName(Locale::KEYNAME_M);
    Input::Engine.KeyTitle[Input::KC_N]          = Locale::Text::KeyName(Locale::KEYNAME_N);
    Input::Engine.KeyTitle[Input::KC_O]          = Locale::Text::KeyName(Locale::KEYNAME_O);
    Input::Engine.KeyTitle[Input::KC_P]          = Locale::Text::KeyName(Locale::KEYNAME_P);
    Input::Engine.KeyTitle[Input::KC_Q]          = Locale::Text::KeyName(Locale::KEYNAME_Q);
    Input::Engine.KeyTitle[Input::KC_R]          = Locale::Text::KeyName(Locale::KEYNAME_R);
    Input::Engine.KeyTitle[Input::KC_S]          = Locale::Text::KeyName(Locale::KEYNAME_S);
    Input::Engine.KeyTitle[Input::KC_T]          = Locale::Text::KeyName(Locale::KEYNAME_T);
    Input::Engine.KeyTitle[Input::KC_U]          = Locale::Text::KeyName(Locale::KEYNAME_U);
    Input::Engine.KeyTitle[Input::KC_V]          = Locale::Text::KeyName(Locale::KEYNAME_V);
    Input::Engine.KeyTitle[Input::KC_W]          = Locale::Text::KeyName(Locale::KEYNAME_W);
    Input::Engine.KeyTitle[Input::KC_X]          = Locale::Text::KeyName(Locale::KEYNAME_X);
    Input::Engine.KeyTitle[Input::KC_Y]          = Locale::Text::KeyName(Locale::KEYNAME_Y);
    Input::Engine.KeyTitle[Input::KC_Z]          = Locale::Text::KeyName(Locale::KEYNAME_Z);
    Input::Engine.KeyTitle[Input::KC_NUM0]       = Locale::Text::KeyName(Locale::KEYNAME_NUM_0);
    Input::Engine.KeyTitle[Input::KC_NUM1]       = Locale::Text::KeyName(Locale::KEYNAME_NUM_1);
    Input::Engine.KeyTitle[Input::KC_NUM2]       = Locale::Text::KeyName(Locale::KEYNAME_NUM_2);
    Input::Engine.KeyTitle[Input::KC_NUM3]       = Locale::Text::KeyName(Locale::KEYNAME_NUM_3);
    Input::Engine.KeyTitle[Input::KC_NUM4]       = Locale::Text::KeyName(Locale::KEYNAME_NUM_4);
    Input::Engine.KeyTitle[Input::KC_NUM5]       = Locale::Text::KeyName(Locale::KEYNAME_NUM_5);
    Input::Engine.KeyTitle[Input::KC_NUM6]       = Locale::Text::KeyName(Locale::KEYNAME_NUM_6);
    Input::Engine.KeyTitle[Input::KC_NUM7]       = Locale::Text::KeyName(Locale::KEYNAME_NUM_7);
    Input::Engine.KeyTitle[Input::KC_NUM8]       = Locale::Text::KeyName(Locale::KEYNAME_NUM_8);
    Input::Engine.KeyTitle[Input::KC_NUM9]       = Locale::Text::KeyName(Locale::KEYNAME_NUM_9);
    Input::Engine.KeyTitle[Input::KC_NUMMUL]     = Locale::Text::KeyName(Locale::KEYNAME_MUL);
    Input::Engine.KeyTitle[Input::KC_NUMPLUS]    = Locale::Text::KeyName(Locale::KEYNAME_ADD);
    Input::Engine.KeyTitle[Input::KC_NUMDOT]     = Locale::Text::KeyName(Locale::KEYNAME_DOT);
    Input::Engine.KeyTitle[Input::KC_NUMMINUS]   = Locale::Text::KeyName(Locale::KEYNAME_SUB);
    Input::Engine.KeyTitle[Input::KC_NUMENTER]   = Locale::Text::KeyName(Locale::KEYNAME_ENTER);
    Input::Engine.KeyTitle[Input::KC_NUMDIV]     = Locale::Text::KeyName(Locale::KEYNAME_DIV);
    Input::Engine.KeyTitle[Input::KC_EXTRA1]     = Locale::Text::KeyName(Locale::KEYNAME_EXTRA_1);
    Input::Engine.KeyTitle[Input::KC_EXTRA2]     = Locale::Text::KeyName(Locale::KEYNAME_EXTRA_2);
    Input::Engine.KeyTitle[Input::KC_EXTRA3]     = Locale::Text::KeyName(Locale::KEYNAME_EXTRA_3);
    Input::Engine.KeyTitle[Input::KC_EXTRA4]     = Locale::Text::KeyName(Locale::KEYNAME_EXTRA_4);
    Input::Engine.KeyTitle[Input::KC_EXTRA5]     = Locale::Text::KeyName(Locale::KEYNAME_EXTRA_5);
    Input::Engine.KeyTitle[Input::KC_EXTRA6]     = Locale::Text::KeyName(Locale::KEYNAME_EXTRA_6);
    Input::Engine.KeyTitle[Input::KC_EXTRA7]     = Locale::Text::KeyName(Locale::KEYNAME_EXTRA_7);
    Input::Engine.KeyTitle[Input::KC_EXTRA8]     = Locale::Text::KeyName(Locale::KEYNAME_EXTRA_8);
    Input::Engine.KeyTitle[Input::KC_EXTRA9]     = Locale::Text::KeyName(Locale::KEYNAME_EXTRA_9);
    Input::Engine.KeyTitle[Input::KC_EXTRA10]    = Locale::Text::KeyName(Locale::KEYNAME_EXTRA_10);
    Input::Engine.KeyTitle[Input::KC_EXTRA11]    = Locale::Text::KeyName(Locale::KEYNAME_EXTRA_11);
    Input::Engine.KeyTitle[Input::KC_EXTRA12]    = Locale::Text::KeyName(Locale::KEYNAME_EXTRA_12);
    Input::Engine.KeyTitle[Input::KC_EXTRA13]    = Locale::Text::KeyName(Locale::KEYNAME_EXTRA_13);
    Input::Engine.KeyTitle[Input::KC_EXTRA14]    = Locale::Text::KeyName(Locale::KEYNAME_EXTRA_14);
    Input::Engine.KeyTitle[Input::KC_EXTRA15]    = Locale::Text::KeyName(Locale::KEYNAME_EXTRA_15);
    Input::Engine.KeyTitle[Input::KC_EXTRA16]    = Locale::Text::KeyName(Locale::KEYNAME_EXTRA_16);
    Input::Engine.KeyTitle[Input::KC_EXTRA17]    = Locale::Text::KeyName(Locale::KEYNAME_EXTRA_17);
    Input::Engine.KeyTitle[Input::KC_EXTRA18]    = Locale::Text::KeyName(Locale::KEYNAME_EXTRA_18);
    
    Input::Engine.KeyTitle[Input::KC_MMB]        = Locale::Text::KeyName(Locale::KEYNAME_MIDDLE_MOUSE);

    Input::Engine.KeyTitle[Input::KC_JOYB0]      = Locale::Text::KeyName(Locale::KEYNAME_JOYB0);
    Input::Engine.KeyTitle[Input::KC_JOYB1]      = Locale::Text::KeyName(Locale::KEYNAME_JOYB1);
    Input::Engine.KeyTitle[Input::KC_JOYB2]      = Locale::Text::KeyName(Locale::KEYNAME_JOYB2);
    Input::Engine.KeyTitle[Input::KC_JOYB3]      = Locale::Text::KeyName(Locale::KEYNAME_JOYB3);
    Input::Engine.KeyTitle[Input::KC_JOYB4]      = Locale::Text::KeyName(Locale::KEYNAME_JOYB4);
    Input::Engine.KeyTitle[Input::KC_JOYB5]      = Locale::Text::KeyName(Locale::KEYNAME_JOYB5);
    Input::Engine.KeyTitle[Input::KC_JOYB6]      = Locale::Text::KeyName(Locale::KEYNAME_JOYB6);
    Input::Engine.KeyTitle[Input::KC_JOYB7]      = Locale::Text::KeyName(Locale::KEYNAME_JOYB7);
}


int yw_loadSky(NC_STACK_ypaworld *yw, const std::string &skyname)
{
    std::string tmprsrc = Common::Env.SetPrefix("rsrc", "data:");
    
    std::string skyfilename = fmt::sprintf("data:%s", skyname);

    NC_STACK_base *sky = Utils::ProxyLoadBase(skyfilename);
    yw->_skyObject = sky;
    if ( !sky )
    {
        ypa_log_out("Couldn't create %s\n", skyfilename.c_str());
        return 0;
    }
    
    Common::Env.SetPrefix("rsrc", tmprsrc);
    
    sky->SetStatic(true); // Don't rotate sky
    sky->SetVizLimit(yw->_skyVizLimit);
    sky->SetFadeLength(yw->_skyFadeLength);
    sky->ComputeStaticFog();
    sky->MakeVBO();
    return 1;
}

void NC_STACK_ypaworld::listSaveDir(const std::string &saveDir)
{
    auto savedStatuses = _playersStats;
    auto savedCallsign = _GameShell->netPlayerName;
    auto savedMaxroboenrgy = _maxRoboEnergy;
    auto savedMaxreloadconst = _maxReloadConst;

    FSMgr::DirIter dir = uaOpenDir(saveDir);
    if ( dir )
    {
        FSMgr::iNode *dirNode;
        while ( dir.getNext(&dirNode) )
        {
            if ( dirNode->getType() == FSMgr::iNode::NTYPE_DIR )
            {
                if ( StriCmp(dirNode->getName(), ".") && StriCmp(dirNode->getName(), "..") )
                {
                    _GameShell->profiles.emplace_back();
                    ProfilesNode &profile = _GameShell->profiles.back();

                    profile.name = dirNode->getName();

                    ScriptParser::HandlersList hndls{
                        new World::Parsers::UserParser(this)
                    };
                    std::string buf = fmt::sprintf("%s/%s/user.txt\n", saveDir, dirNode->getName());

                    if ( !ScriptParser::ParseFile(buf, hndls, ScriptParser::FLAG_SKIP_UNKNOWN) )
                        ypa_log_out("Warning, cannot parse %s for time scanning\n", buf.c_str());
                    profile.fraction = 1;
                    profile.totalElapsedTime = _playersStats[1].ElapsedTime;
                }
            }
        }
    }
    else
    {
        ypa_log_out("Unknown Game-Directory %s\n", saveDir.c_str());
    }

    _playersStats = savedStatuses;
    _maxReloadConst = savedMaxreloadconst;
    _maxRoboEnergy = savedMaxroboenrgy;
    _GameShell->netPlayerName = savedCallsign;
}


void listLocaleDir(UserData *usr, const char *dirname)
{
    std::string *deflng = NULL;
    FSMgr::DirIter dir = uaOpenDir(dirname);
    if ( dir )
    {
        FSMgr::iNode *node;
        while ( dir.getNext(&node) )
        {
            std::string tmp = node->getName();
            size_t extPos = tmp.rfind(".LNG");
            if ( extPos == std::string::npos )
                extPos = tmp.rfind(".lng");;
            /*if ( !v3 )
              v3 = strstr(v18.e_name, ".dll");
            if ( !v3 )
              v3 = strstr(v18.e_name, ".DLL");*/

            if ( node->getType() == FSMgr::iNode::NTYPE_FILE && extPos != std::string::npos )
            {
                tmp.erase(extPos);

                for (size_t i = 0; i < tmp.length(); i++)
                    tmp[i] = std::toupper(tmp[i]);

                bool finded = false;

                for(const auto &x : usr->lang_dlls)
                {
                    if ( !StriCmp( x, tmp ) )
                    {
                        finded = true;
                        break;
                    }
                }

                if ( !finded )
                {
                    usr->lang_dlls.emplace_back();
                    std::string &elm = usr->lang_dlls.back();

                    elm = tmp;

                    if ( !StriCmp(elm, "language") )
                        deflng = &elm;
                }
            }
        }
    }
    else
    {
        ypa_log_out("Unknown Locale-Directory %s\n", dirname);
    }

    if ( deflng )
        usr->default_lang_dll = deflng;
}

void UserData::CloseSaveLoadMenu()
{
    disk_button->HideScreen();

    p_YW->GuiWinClose( &disk_listvw );

    if ( diskEnterFromMapSelect )
    {
        EnvMode = ENVMODE_SINGLEPLAY;
        sub_bar_button->ShowScreen();
    }
    else
    {
        EnvMode = ENVMODE_TITLE;
        titel_button->ShowScreen();
    }

    diskScreenMode = 0;
}



void NC_STACK_ypaworld::PlayIntroMovie()
{
    if ( !_movies[World::MOVIE_INTRO].empty() )
    {
        std::string buf = correctSeparatorAndExt( Common::Env.ApplyPrefix(_movies[World::MOVIE_INTRO]) );
        
        if ( IsMoviesEnabled() )
        {
            GFX::Engine.EndFrame();
            System::Movie.PlayMovie(buf, _GameShell->soundVolume);
            GFX::Engine.BeginFrame();
        }

        Input::Engine.QueryInput(&input_states);
        input_states.KbdLastHit = Input::KC_NONE;
        input_states.KbdLastDown = Input::KC_NONE;
        input_states.HotKeyID = -1;
    }
}



// The levels a network game can be hosted on: any
void CollectNetworkLevels(UserData *usr)
{
    usr->mapDescriptions.clear();
    
    for (size_t i = 0; i < usr->p_YW->_globalMapRegions.MapRegions.size(); i++)
    {
        if (usr->p_YW->_globalMapRegions.MapRegions[i].Status != TMapRegionInfo::STATUS_NONE)
            usr->mapDescriptions.push_back( UserData::TMapDescription(i, usr->p_YW->GetLevelName(i)) );
    }

    std::stable_sort(usr->mapDescriptions.begin(), usr->mapDescriptions.end(), UserData::TMapDescription::compare);
}


void UserData::GameShellUiOpenNetwork()
{
    titel_button->HideScreen();

    network_button->ShowScreen();

    EnvMode = ENVMODE_NETPLAY;

    ShowServerList();
}



// A copy of a file as it is, byte for byte
void CopyFileBytes(const std::string &srcPath, const std::string &dstPath)
{
    FSMgr::FileHandle *f1 = uaOpenFileAlloc(srcPath, "rb");
    if ( f1 )
    {
        FSMgr::FileHandle *f2 = uaOpenFileAlloc(dstPath, "wb");

        if ( f2 )
        {
            char buf[65536];
            size_t got;

            while ( (got = f1->read(buf, sizeof(buf))) > 0 )
                f2->write(buf, got);

            delete f2;
        }

        delete f1;
    }
}

void CopyTextFile(const std::string &srcPath, const std::string &dstPath)
{
    FSMgr::FileHandle *f1 = uaOpenFileAlloc(srcPath, "r");
    if ( f1 )
    {
        FSMgr::FileHandle *f2 = uaOpenFileAlloc(dstPath, "w");

        if ( f2 )
        {
            char line[300];

            while ( f1->gets(line, 299) )
                f2->puts(line);

            delete f2;
        }

        delete f1;
    }
}

void  UserData::SaveProfile()
{
    std::string oldsave;

    if ( diskListActiveElement )
    {
        if ( StriCmp(userNameDir, UserName) )
            DeleteDirContents(fmt::sprintf("save:%s", userNameDir));
    }
    else
    {
        profiles.emplace_back();
        ProfilesNode &profile = profiles.back();

        profile.name = userNameDir;

        std::string tmp = fmt::sprintf("save:%s", userNameDir);
        if ( !uaCreateDir(tmp) )
        {
            ypa_log_out("Unable to create directory %s\n", tmp.c_str());
            return;
        }

        disk_listvw.numEntries++;
        diskListActiveElement = disk_listvw.numEntries;
    }

    if ( ! p_YW->SaveSettings(this, fmt::sprintf("%s/user.txt", userNameDir), World::SDF_ALL) )
        ypa_log_out("Warning! Error while saving user data for %s\n", userNameDir.c_str());

    oldsave = fmt::sprintf("save:%s", UserName);

    if ( StriCmp(userNameDir, UserName) )
    {
        FSMgr::DirIter dir = uaOpenDir(oldsave);
        if ( dir )
        {
            FSMgr::iNode *node;
            while ( dir.getNext(&node) )
            {
                std::string tmp = node->getName();
                std::string srcPath = fmt::sprintf("%s/%s", oldsave, tmp);
                std::string dstPath = fmt::sprintf("save:%s/%s", userNameDir, tmp);

                if ( node->getType() != FSMgr::iNode::NTYPE_FILE )
                    continue;

                // The saved game and the won levels' ends, recordings
                if ( tmp.rfind(".sav") != std::string::npos || tmp.rfind(".SAV") != std::string::npos
                     || tmp.rfind(".won") != std::string::npos || tmp.rfind(".WON") != std::string::npos )
                    CopyFileBytes(srcPath, dstPath);
                else if ( tmp.rfind(".def") != std::string::npos || tmp.rfind(".DEF") != std::string::npos )
                    CopyTextFile(srcPath, dstPath);
            }
        }
    }

    diskScreenMode = 0;
    UserName = userNameDir;

    disk_button->HideScreen();

    p_YW->GuiWinClose( &disk_listvw );

    if ( diskEnterFromMapSelect )
    {
        EnvMode = ENVMODE_SINGLEPLAY;

        sub_bar_button->ShowScreen();
    }
    else
    {
        EnvMode = ENVMODE_TITLE;

        titel_button->ShowScreen();
    }
}

void ClearProtos(NC_STACK_ypaworld *yw)
{
    yw->_roboProtos.clear();
    yw->_buildProtos.clear();
    
    yw->_weaponProtos.clear();

    yw->_vhclProtos.clear();
}

void LoadEnabledLevels(NC_STACK_ypaworld *yw)
{
    int loaded = 0;

    if ( yw->_GameShell )
    {
        FSMgr::FileHandle *fil = uaOpenFileAlloc("env:levels.def", "r");

        if ( fil )
        {
            std::string line;
            if ( fil->ReadLine(&line) )
            {
                Stok parse(line, "\t ,");
                std::string token;
                while( parse.GetNext(&token) )
                {
                    uint32_t tmp = std::stol(token, 0, 10);

                    if (tmp < 256)
                        yw->_globalMapRegions.MapRegions[tmp].Status = TMapRegionInfo::STATUS_ENABLED;
                }
            }

            loaded = 1;
            delete fil;
        }
    }

    if ( !loaded )
    {
        yw->_globalMapRegions.MapRegions[1].Status = TMapRegionInfo::STATUS_ENABLED;
        yw->_globalMapRegions.MapRegions[25].Status = TMapRegionInfo::STATUS_ENABLED;
        yw->_globalMapRegions.MapRegions[26].Status = TMapRegionInfo::STATUS_ENABLED;
        yw->_globalMapRegions.MapRegions[27].Status = TMapRegionInfo::STATUS_ENABLED;
    }
}

void UserData::CreateNewProfile()
{
    if ( ! p_YW->SaveSettings(this, fmt::sprintf("%s/user.txt", UserName), World::SDF_ALL) )
        ypa_log_out("Warning! Error while saving user data for %s\n", UserName.c_str());

    if ( diskListActiveElement )
    {
        DeleteDirContents(fmt::sprintf("save:%s", userNameDir));
    }
    else
    {
        profiles.emplace_back();
        ProfilesNode &profile = profiles.back();

        profile.name = userNameDir;

        std::string dirPath = fmt::sprintf("save:%s", userNameDir);

        if ( !uaCreateDir(dirPath) )
        {
            ypa_log_out("Unable to create directory %s\n", dirPath.c_str());
            return;
        }

        UserName = userNameDir;
        disk_listvw.numEntries++;
        diskListActiveElement = disk_listvw.numEntries;
    }

    p_YW->_levelInfo.Buddies.clear();

    ClearProtos(p_YW);
    
    p_YW->_tutorialHints.Stop();

    if ( p_YW->ProtosInit() )
    {
        for (TMapRegionInfo &mp : p_YW->_globalMapRegions.MapRegions)
        {
            if ( mp.Status != TMapRegionInfo::STATUS_NONE && mp.Status != TMapRegionInfo::STATUS_NETWORK )
                mp.Status = TMapRegionInfo::STATUS_DISABLED;
        }

        LoadEnabledLevels(p_YW);

        p_YW->_maxRoboEnergy = 0;
        p_YW->_maxReloadConst = 0;

        p_YW->_playersStats.fill(World::TPlayerStatus());

        diskScreenMode = 0;

        p_YW->_beamEnergyCapacity = p_YW->_beamEnergyStart;

        p_YW->_levelInfo.JodieFoster.fill(0);

        LookForSavedGamesAgain();

        disk_button->HideScreen();

        p_YW->GuiWinClose( &disk_listvw );

        EnvMode = ENVMODE_SINGLEPLAY;

        sub_bar_button->ShowScreen();
    }
    else
    {
        ypa_log_out("Warning, error while parsing prototypes\n");
    }
}

void UserData::HideConfirmDialog()
{
    NC_STACK_button::WidgetState btnState;
    btnState.butID = 1300;
    confirm_button->Disable(&btnState);

    btnState.butID = 1301;
    confirm_button->Disable(&btnState);

    confirm_button->HideScreen();

    confirmMode = 0;
}

// C++14 needs the definitions, for code that takes them by reference.
constexpr int32_t TViewDistance::ALL_SECTORS;
constexpr float TViewDistance::UNLIMITED;

TViewDistance NC_STACK_ypaworld::GetViewDistance() const
{
    if ( _viewDistanceSet )
        return _viewDistance;

    return GetDefaultViewDistance();
}

TViewDistance NC_STACK_ypaworld::GetDefaultViewDistance() const
{
    // The fog is each object's own then, which the world sets to these
    // distances when it loads them.
    TViewDistance view;
    view.SectorRadius = (_renderSectors - 1) / 2;
    view.FogStart = _normalVizLimit - _normalFadeLength;
    view.FogEnd = _normalVizLimit;
    return view;
}

void NC_STACK_ypaworld::SetViewDistance(const TViewDistance &view)
{
    _viewDistance = view;

    if ( _viewDistance.SectorRadius < 0 )
        _viewDistance.SectorRadius = 0;

    if ( _viewDistance.ClipDistance < 1.0 )
        _viewDistance.ClipDistance = 1.0;

    // GL fog needs an end beyond its start.
    if ( _viewDistance.FogEnd < 1.0 )
        _viewDistance.FogEnd = 1.0;

    if ( _viewDistance.FogStart > _viewDistance.FogEnd - 1.0 )
        _viewDistance.FogStart = _viewDistance.FogEnd - 1.0;

    // And the fading too, not to divide by zero.
    if ( _viewDistance.FadeOutEnd < 1.0 )
        _viewDistance.FadeOutEnd = 1.0;

    if ( _viewDistance.FadeOutStart > _viewDistance.FadeOutEnd - 1.0 )
        _viewDistance.FadeOutStart = _viewDistance.FadeOutEnd - 1.0;

    _viewDistanceSet = true;
}

void NC_STACK_ypaworld::ResetViewDistance()
{
    _viewDistanceSet = false;
}

int32_t NC_STACK_ypaworld::GetMapSectorRadius() const
{
    return std::max(_mapSize.x + _mapSize.y - 2, 0);
}

float NC_STACK_ypaworld::GetMapDiagonal() const
{
    return vec2d(_mapSize.x, _mapSize.y).length() * World::CVSectorLength;
}

//Options OK
void UserData::ApplyOptions()
{
    NC_STACK_ypaworld *yw = p_YW;

    bool forceChange = false;

    if ( _settingsChangeOptions & 0x200 )
    {
        if ( confSoundFlags & World::SF_CDSOUND )
        {
            soundFlags |= World::SF_CDSOUND;
            yw->_preferences |= World::PREF_CDMUSICDISABLE;

            SFXEngine::SFXe.SetMusicIgnoreCommandsFlag(true);
            if ( shelltrack )
            {
                SFXEngine::SFXe.SetMusicTrack(shelltrack, shelltrack__adv.min_delay, shelltrack__adv.max_delay);
                SFXEngine::SFXe.PlayMusicTrack();
            }
        }
        else
        {
            soundFlags &= ~World::SF_CDSOUND;
            yw->_preferences &= ~World::PREF_CDMUSICDISABLE;

            SFXEngine::SFXe.StopMusicTrack();
            SFXEngine::SFXe.SetMusicIgnoreCommandsFlag(false);
        }

    }

    if ( _settingsChangeOptions & 2 )
    {
        if ( confSoundFlags & World::SF_INVERTLR )
        {
            soundFlags |= World::SF_INVERTLR;
            SFXEngine::SFXe.setReverseStereo(1);
        }
        else
        {
            soundFlags &= ~World::SF_INVERTLR;
            SFXEngine::SFXe.setReverseStereo(0);
        }
    }

    if ( _settingsChangeOptions & 8 )
    {
        if ( confGFXFlags & World::GFX_FLAG_SKYRENDER )
        {
            GFXFlags |= World::GFX_FLAG_SKYRENDER;
            yw->setYW_skyRender(1);
        }
        else
        {
            GFXFlags &= ~World::GFX_FLAG_SKYRENDER;
            yw->setYW_skyRender(0);
        }

    }

    if ( _settingsChangeOptions & 0x20 )
    {
        enemyIndicator = confEnemyIndicator;

        if ( enemyIndicator )
            p_YW->_preferences |= World::PREF_ENEMYINDICATOR;
        else
            p_YW->_preferences &= ~World::PREF_ENEMYINDICATOR;
    }

    if ( _settingsChangeOptions & 0x40 )
    {
        fxnumber = confFxNumber;
        yw->_fxLimit = fxnumber;
    }

    if ( _settingsChangeOptions & 0x100 )
    {
        musicVolume = confMusicVolume;

        SFXEngine::SFXe.SetMusicVolume(confMusicVolume);
    }

    if ( _settingsChangeOptions & 0x80 )
    {
        soundVolume = confSoundVolume;
        SFXEngine::SFXe.setMasterVolume(soundVolume);
    }

    if ( _settingsChangeOptions & 0x1000 )
    {
        if ( !conf3DGuid.empty() )
        {
            if ( StriCmp(conf3DGuid, win3d_guid) )
            {
                win3d_name = conf3DName;
                win3d_guid = conf3DGuid;

                GFX::Engine.SetDeviceByGUID(win3d_guid); // Saved, for the next start

                forceChange = true;
            }
        }
    }

    if ( _settingsChangeOptions & 0x400 )
    {
        if ( confGFXFlags & World::GFX_FLAG_WINDOWED )
            GFXFlags |= World::GFX_FLAG_WINDOWED;
        else
            GFXFlags &= ~World::GFX_FLAG_WINDOWED;

        forceChange = true;
    }

    if ( _settingsChangeOptions & 0x2000 )
    {
        if ( confGFXFlags & World::GFX_FLAG_VSYNC )
            GFXFlags |= World::GFX_FLAG_VSYNC;
        else
            GFXFlags &= ~World::GFX_FLAG_VSYNC;

        GFX::Engine.SetVsync( IsVsyncFlag() );
    }

    if ( _settingsChangeOptions & OPT_CHG_FILTERING )
        GFX::Engine.SetTextureFiltering(confFiltering);

    if ( _settingsChangeOptions & OPT_CHG_MOVIES )
        yw->SetMoviesEnabled(confMovies);

    if ( _settingsChangeOptions & OPT_CHG_MAXFPS )
        GFX::Engine.fpsLimitter(confMaxFps);

    if ( _settingsChangeOptions & OPT_CHG_CHANNELS )
        SFXEngine::SFXe.SetChannels(confSoundChannels);

    // Host stations take it when they are made, so from the next level
    if ( _settingsChangeOptions & OPT_CHG_AITIMELINE )
        yw->SetAITimeline(confAITimeline);

    if ( forceChange )
    {
        yw->SetWindowed( IsWindowedFlag() );
    }

    _settingsChangeOptions = 0;
    EnvMode = ENVMODE_TITLE;

    video_button->HideScreen();

    if ( d3d_listvw.IsOpen() )
        p_YW->GuiWinClose( &d3d_listvw );

    NC_STACK_button::WidgetState btnState;
    btnState.state = 2;
    btnState.butID = 1172;
    video_button->SetState(&btnState);

    titel_button->ShowScreen();
}


int UserData::IsSaveGameOutdated()
{
    FSMgr::FileHandle *fl = uaOpenFileAlloc(fmt::sprintf("save:%s/sgisold.txt",UserName), "r");
    if ( !fl )
        return 0;

    delete fl;
    return 1;
}



void UserData::ShowToolTip(int id)
{
    switch (id)
    {
    default:
        break;

    case UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_SAVE_LOAD:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_PROFILESCREEN);
        break;

    case UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_CUSTOM_LEVELS:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_CUSTOMLEVELS);
        break;

    case 1183: // The options' Input Settings
        p_YW->SetShowingTooltip(Locale::TIP_MENU_INPUTSCREEN);
        break;

    case UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_OPTIONS:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_VIDEOSCREEN);
        break;

    case 1005:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_SOUNDSCREEN);
        break;

    case UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_QUIT:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_QUIT);
        break;

    case UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_LANGUAGE:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_LANGSCREEN);
        break;

    case 1011:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_BRIEFRESET);
        break;

    case 1013:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_BRIEFFAST);
        break;

    case 1014:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_PLAYLEVEL);
        break;

    case 1015:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_LOADLAST);
        break;

    case UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_MULTIPLAYER:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_NETSCREEN);
        break;

    case UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_REPLAYS:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_REPLAYS);
        break;

    case 1052:
    case 1107:
    case 1167:
    case 1218:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_HELP);
        break;

    case 1009:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_CONTINUE);
        break;

    case 1022:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_VIEWREPLAY);
        break;

    case 1023:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_SAVEREPLAY);
        break;

    case 1401:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_REPLAYVIEW);
        break;

    case 1402:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_REPLAYDELETE);
        break;

    case 1403:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_TOMAIN);
        break;

    case 1404:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_SAVELEVEL);
        break;

    case 1423:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_CUSTOMPLAY);
        break;

    case 1424:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_CUSTOMDELETE);
        break;

    case 1425:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_TOMAIN);
        break;

    case UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_SINGLE_PLAYER:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_LVLSELECTMAP);
        break;

    case 1019:
        if ( p_YW->_levelInfo.State == TLevelInfo::STATE_MENU )
            p_YW->SetShowingTooltip(Locale::TIP_MENU_TOMAIN);
        else if ( p_YW->_levelInfo.State == TLevelInfo::STATE_DEBRIEFING )
            p_YW->SetShowingTooltip(Locale::TIP_MENU_EXITDEBRIEF);
        else
            p_YW->SetShowingTooltip(Locale::TIP_MENU_BACKTOLVLSEL);
        break;

    case 1020:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_GOTOLOADSAVE);
        break;

    case 1050:
        p_YW->SetShowingTooltip(Locale::TIP_INPUT_USEJOY);
        break;

    case 1051:
        p_YW->SetShowingTooltip(Locale::TIP_INPUT_APPLY);
        break;

    case 1053:
        p_YW->SetShowingTooltip(Locale::TIP_INPUT_RESET);
        break;

    case 1054:
        p_YW->SetShowingTooltip(Locale::TIP_INPUT_CANCEL);
        break;

    case 1055:
        p_YW->SetShowingTooltip(Locale::TIP_INPUT_FFJOY);
        break;

    case 1056:
        p_YW->SetShowingTooltip(Locale::TIP_INPUT_REMOVEKEY);
        break;

    case 1061:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_ALTJOY);
        break;

    case 1101:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_LOADUSER);
        break;

    case 1102:
        p_YW->SetShowingTooltip(Locale::TIP_PROFILE_DEL);
        break;

    case 1103:
        p_YW->SetShowingTooltip(Locale::TIP_PFOFILE_NEW);
        break;

    case 1104:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_SAVEUSER);
        break;

    case 1105:
        switch ( diskScreenMode )
        {
        case 1:
            p_YW->SetShowingTooltip(Locale::TIP_PFOFILE_SAVETHIS);
            break;
        case 2:
            p_YW->SetShowingTooltip(Locale::TIP_PFOFILE_LOADTHIS);
            break;
        case 3:
            p_YW->SetShowingTooltip(Locale::TIP_PFOFILE_NEWTHIS);
            break;
        case 4:
            p_YW->SetShowingTooltip(Locale::TIP_PFOFILE_DELTHIS);
            break;
        default:
            break;
        }
        break;

    case 1106:
        switch ( diskScreenMode )
        {
        case 0:
            p_YW->SetShowingTooltip(Locale::TIP_PFOFILE_CLOSE);
            break;
        case 1:
            p_YW->SetShowingTooltip(Locale::TIP_PROFILE_CANCELSAVE);
            break;
        case 2:
            p_YW->SetShowingTooltip(Locale::TIP_PROFILE_CANCELLOAD);
            break;
        case 3:
            p_YW->SetShowingTooltip(Locale::TIP_PROFILE_CANCELNEW);
            break;
        case 4:
            p_YW->SetShowingTooltip(Locale::TIP_PROFILE_CANCELDEL);
            break;
        default:
            break;
        }
        break;
    case 1151:
        p_YW->SetShowingTooltip(Locale::TIP_CONF_CHANNELS);
        break;

    case 1152:
        p_YW->SetShowingTooltip(Locale::TIP_CONF_FXVOLUME);
        break;

    case 1154:
        p_YW->SetShowingTooltip(Locale::TIP_CONF_MUSICVOLUME);
        break;

    case 1159:
        p_YW->SetShowingTooltip(Locale::TIP_CONF_EXPLODES);
        break;

    case 1160:
        p_YW->SetShowingTooltip(Locale::TIP_CONF_SKY);
        break;

    case 1161:
        p_YW->SetShowingTooltip(Locale::TIP_CONF_APPLY);
        break;

    case 1162:
        p_YW->SetShowingTooltip(Locale::TIP_CONF_CLOSE);
        break;

    case 1163:
        p_YW->SetShowingTooltip(Locale::TIP_CONF_ENEMYSIGNS);
        break;

    case 1164:
        p_YW->SetShowingTooltip(Locale::TIP_CONF_MUSIC);
        break;

    case 1166:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_WINDOWED); // windowed
        break;

    case 1174:
        p_YW->SetShowingTooltip(Locale::TIP_CONF_TEXFILTER);
        break;

    case 1175:
        p_YW->SetShowingTooltip(Locale::TIP_CONF_MOVIES);
        break;

    case 1177:
        p_YW->SetShowingTooltip(Locale::TIP_CONF_MAXFPS);
        break;

    case 1179:
        p_YW->SetShowingTooltip(Locale::TIP_CONF_SNDCHANNELS);
        break;

    case 1181:
        p_YW->SetShowingTooltip(Locale::TIP_CONF_AITIMELINE);
        break;

    case 1172:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_SELRENDERER);
        break;

    case 1201:
        switch ( netSelMode )
        {
        case NETSCREEN_SERVERS:
            p_YW->SetShowingTooltip(Locale::TIP_MENU_NETJOIN);
            break;
        case NETSCREEN_CHOOSE_MAP:
            p_YW->SetShowingTooltip(Locale::TIP_MENU_NETSELLVL);
            break;
        case NETSCREEN_INSESSION:
            p_YW->SetShowingTooltip(Locale::TIP_MENU_NETSTART);
            break;
        default:
            break;
        }
        break;

    case UIWidgets::NETWORK_MENU_WIDGET_IDS::BTN_CREATE_SERVER:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_NETCREATE);
        break;

    case UIWidgets::NETWORK_MENU_WIDGET_IDS::BTN_CONNECT_IP:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_NETCONNECTIP);
        break;

    case UIWidgets::NETWORK_MENU_WIDGET_IDS::BTN_REFRESH:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_NETREFRESH);
        break;

    case 1203:
        if ( netSelMode == NETSCREEN_SERVERS )
            p_YW->SetShowingTooltip(Locale::TIP_MENU_NETCLOSE);
        else
            p_YW->SetShowingTooltip(Locale::TIP_MENU_NETBACKLIST);
        break;

    case 1205:
        if ( netSelMode == NETSCREEN_INSESSION )
            p_YW->SetShowingTooltip(Locale::TIP_MENU_NETFACTION);
        break;

    case 1206:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_SELRESIST);
        break;

    case 1207:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_SELGHOR);
        break;

    case 1208:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_SELMYKO);
        break;

    case 1209:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_SELTAER);
        break;

    case 1219:
        if ( rdyStart )
            p_YW->SetShowingTooltip(Locale::TIP_MENU_NOTREADY);
        else
            p_YW->SetShowingTooltip(Locale::TIP_MENU_READY);
        break;

    case 1225:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_SENDMSG);
        break;

    case 1250:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_LANGCHOOSE);
        break;

    case 1251:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_LANGEXIT);
        break;

    case 1252:
        p_YW->SetShowingTooltip(Locale::TIP_MENU_HELP);
        break;
    }
}

// Go to options menu
void UserData::ShowOptionsMenu()
{
    titel_button->HideScreen();

    video_button->ShowScreen();

    EnvMode = ENVMODE_SETTINGS;
}

void UserData::ShowSaveLoadMenu()
{
    titel_button->HideScreen();

    disk_button->ShowScreen();

    EnvMode = ENVMODE_SELPLAYER;

    for( ProfileList::iterator it = profiles.begin(); it != profiles.end(); it++ )
    {
        if ( !StriCmp(it->name, UserName))
        {
            it->totalElapsedTime = p_YW->_playersStats[1].ElapsedTime;
            break;
        }
    }
    p_YW->GuiWinClose( &disk_listvw );
    p_YW->GuiWinOpen( &disk_listvw );
}

// The input settings, a page of the options: what's changed there waits
// meanwhile for their OK or Cancel
void UserData::ShowInputSettings()
{
    video_button->HideScreen();

    if ( d3d_listvw.IsOpen() )
        p_YW->GuiWinClose( &d3d_listvw );

    button_input_button->ShowScreen();

    EnvMode = ENVMODE_INPUT;
    p_YW->GuiWinClose( &input_listview );
    p_YW->GuiWinOpen( &input_listview );
}

// Back to the options from the input settings
void UserData::CloseInputSettings()
{
    button_input_button->HideScreen();
    p_YW->GuiWinClose( &input_listview );

    video_button->ShowScreen();
    EnvMode = ENVMODE_SETTINGS;
}

void PlayChatVoiceSample(NC_STACK_ypaworld *yw, int arg)
{
    UserData *usr = yw->_GameShell;

    std::string oldRsrc = Common::Env.SetPrefix("rsrc", "data:");

    std::string wavName;
    if ( usr->default_lang_dll )
        wavName = fmt::sprintf("sounds/speech/%s/9%d.wav", *usr->default_lang_dll, arg);
    else
        wavName = fmt::sprintf("sounds/speech/language/9%d.wav", arg);

    if ( !uaFileExist(std::string("rsrc:") + wavName) )
        wavName = fmt::sprintf("sounds/speech/language/9%d.wav", arg);
    
    NC_STACK_sample *&pSmpl = usr->samples1.at(World::SOUND_ID_CHAT);

    if ( pSmpl )
    {
        SFXEngine::SFXe.stopSound(&usr->samples1_info, World::SOUND_ID_CHAT);
        SFXEngine::SFXe.ForceStopSource(&usr->samples1_info, World::SOUND_ID_CHAT);
        pSmpl->Delete();
        pSmpl = NULL;
    }

    pSmpl = Nucleus::CInit<NC_STACK_wav>({{NC_STACK_rsrc::RSRC_ATT_NAME, wavName}});
    if ( pSmpl )
    {
        TSoundSource &pSnd = usr->samples1_info.Sounds.at(World::SOUND_ID_CHAT);
        pSnd.Volume = 500;
        pSnd.Pitch = 0;
        pSnd.PSample = pSmpl->GetSampleData();
        
        SFXEngine::SFXe.startSound(&usr->samples1_info, World::SOUND_ID_CHAT);
    }

    Common::Env.SetPrefix("rsrc", oldRsrc);
}

void AddChatMessage(NC_STACK_ypaworld *yw, const std::string &sender, const std::string &text)
{
    UserData *usr = yw->_GameShell;

    if ( StriCmp(sender, usr->lastSender) )
    {
        // TODO(multiplayer): Drops the oldest line whenever the sender changes, even when the
        // buffer is not full. Probably meant size() >= 31, as below.
        if ( usr->msgBuffers.size() )
            usr->msgBuffers.pop_front();

        usr->msgBuffers.push_back( fmt::sprintf("> %s:", sender));
        usr->lastSender = sender;
    }

    if ( usr->msgBuffers.size() >= 31 )
        usr->msgBuffers.pop_front();

    usr->msgBuffers.push_back( text );
   
    if ( usr->netSelMode == UserData::NETSCREEN_INSESSION )
    {
        int firstShown = usr->msgBuffers.size() - 6;

        if ( firstShown < 0 )
            firstShown = 0;

        yw->_GameShell->network_listvw.firstShownEntries = firstShown;


        yw->_GameShell->network_listvw.numEntries = yw->_GameShell->msgBuffers.size();

        int shownCount;

        if ( usr->network_listvw.numEntries >= 6 )
            shownCount = 6;
        else
            shownCount = usr->network_listvw.numEntries;

        yw->_GameShell->network_listvw.shownEntries = shownCount;
    }
}


void UserData::yw_returnToTitle()
{
    yw_calcPlayerScore(p_YW);
    p_YW->FreeDebrief();

    sub_bar_button->HideScreen();

    titel_button->ShowScreen();

    EnvMode = ENVMODE_TITLE;
    returnToTitle = false;
}

void UserData::ShowLanguageMenu()
{
    titel_button->HideScreen();

    locale_button->ShowScreen();

    EnvMode = ENVMODE_SELLOCALE;
    p_YW->GuiWinClose( &local_listvw );
    p_YW->GuiWinOpen( &local_listvw );

    int i = 0;
    for(const auto &x : lang_dlls)
    {
        if ( &x == default_lang_dll )
            break;

        i++;
    }

    local_listvw.selectedEntry = i;
}

void CancelBriefing(NC_STACK_ypaworld *yw)
{
    yw->_briefScreen.Stage = TBriefengScreen::STAGE_CANCEL;
}

void UserData::ShowConfirmDialog( int mode, const std::string &txt1, const std::string &txt2, int singleButton)
{
    confirmMode = mode;
    confirmText1 = txt1;
    confirmText2 = txt2;
    confirmSingleButton = singleButton;

    NC_STACK_button::WidgetState btnState;
    btnState.butID = 1300;
    confirm_button->Enable(&btnState);


    NC_STACK_button::WidgetPlacement placement;

    if ( singleButton )
    {
        placement.butID = 1300;
        placement.xpos = p_YW->_screenSize.x * 0.4375;
        placement.ypos = -1;
        placement.width = -1;
        //v11 = -1;
        confirm_button->setXYWidth(&placement);
    }
    else
    {
        btnState.butID = 1301;
        confirm_button->Enable(&btnState);

        placement.butID = 1300;
        placement.xpos = p_YW->_screenSize.x * 0.25;
        placement.ypos = -1;
        placement.width = -1;
        //v11 = -1;
        confirm_button->setXYWidth(&placement);

        placement.butID = 1301;
        placement.xpos = p_YW->_screenSize.x * 0.625;
        confirm_button->setXYWidth(&placement);
    }

    confirm_button->SetText(1302, txt1);

    if ( !txt2.empty() )
        confirm_button->SetText(1303, txt2);
    else
        confirm_button->SetText(1303, " ");

    confirm_button->ShowScreen();
}

void BriefRequestPlayLevel(NC_STACK_ypaworld *yw)
{
    yw->_briefScreen.Stage = TBriefengScreen::STAGE_PLAYLEVEL;
}

void BriefRestart(NC_STACK_ypaworld *yw)
{
    yw->_briefScreen.TimerStatus = TBriefengScreen::TIMER_RESTART;
}

void BriefFastForward(NC_STACK_ypaworld *yw)
{
    yw->_briefScreen.TimerStatus = TBriefengScreen::TIMER_FAST;
}


void UserData::InputConfCancel()
{
    for(TInputConf &konf : InputConfig)
    {
        konf.PKeyCode = konf.PKeyCodeBkp;
        konf.NKeyCode = konf.NKeyCodeBkp;
    }
}

void UserData::InputPageCancel()
{
    InputConfCancel();

    NC_STACK_button::WidgetState btnState;

    inputChangedParts = 0;

    btnState.butID = 1050;
    btnState.state = (joystickEnabled == false) + 1;
    button_input_button->SetState(&btnState);

    btnState.state = (altJoystickEnabled == false) + 1;
    btnState.butID = 1061;
    button_input_button->SetState(&btnState);

    btnState.butID = 1055;
    btnState.state = ((p_YW->_preferences & World::PREF_FFDISABLE) != 0) + 1;
    button_input_button->SetState(&btnState);

    CloseInputSettings();
}

void UserData::InputConfCopyToBackup()
{
    for(TInputConf &konf : InputConfig)
    {
        konf.PKeyCodeBkp = konf.PKeyCode;
        konf.NKeyCodeBkp = konf.NKeyCode;
    }
}

int NC_STACK_ypaworld::InputConfigLoadDefault()
{
    std::string file = fmt::sprintf("data:settings/%s/input.def", Locale::Text::GetLocaleName());

    ScriptParser::HandlersList hndls
    {
        new World::Parsers::InputParser(this)
    };

    return ScriptParser::ParseFile(file, hndls, 0);
}

void UserData::InputConfigRestoreDefault()
{
    if ( p_YW->InputConfigLoadDefault() )
    {
        for(TInputConf &konf : InputConfig)
        {
            konf.PKeyCodeDef = konf.PKeyCode;
            konf.NKeyCodeDef = konf.NKeyCode;
        }
    }
    for(TInputConf &konf : InputConfig)
    {
        konf.PKeyCode = konf.PKeyCodeDef;
        konf.NKeyCode = konf.NKeyCodeDef;
    }
}

constexpr std::array<int, 7> UserData::FpsLimits;

int UserData::FpsLimitStep(int fps)
{
    if ( fps == 0 )
        return 0;

    if ( fps < 0 || fps > 1000 )
        return FpsLimits.size() - 1;

    int step = 1;
    for (size_t i = 2; i < FpsLimits.size() - 1; i++)
    {
        if ( std::abs(FpsLimits.at(i) - fps) < std::abs(FpsLimits.at(step) - fps) )
            step = i;
    }
    return step;
}

std::string UserData::FpsLimitText(int fps)
{
    if ( fps == 0 )
        return Locale::Text::Dialogs(Locale::DLG_S_FPSAUTO);

    if ( fps < 0 || fps > 1000 )
        return Locale::Text::Dialogs(Locale::DLG_S_FPSOFF);

    return fmt::sprintf("%d", fps);
}

std::string UserData::AITimelineText(int32_t ms)
{
    const std::string &min = Locale::Text::Dialogs(Locale::DLG_S_MINUTES);

    if ( ms % 60000 == 0 )
        return fmt::sprintf("%d %s", ms / 60000, min);

    return fmt::sprintf("%d:%02d %s", ms / 60000, (ms / 1000) % 60, min);
}

void UserData::SetEngineOptionWidgets()
{
    confFiltering = GFX::Engine.GetTextureFiltering();
    confMovies = p_YW->IsMoviesEnabled();
    confMaxFps = GFX::Engine.GetFpsLimitSetting();
    confSoundChannels = SFXEngine::SFXe.GetChannels();
    confAITimeline = p_YW->GetAITimeline();

    NC_STACK_button::WidgetState btnState;
    btnState.butID = 1174;
    btnState.state = (!confFiltering) + 1;
    video_button->SetState(&btnState);

    btnState.butID = 1175;
    btnState.state = (!confMovies) + 1;
    video_button->SetState(&btnState);

    NC_STACK_button::Slider *slider = video_button->GetSliderData(1177);
    slider->value = FpsLimitStep(confMaxFps);
    video_button->Refresh(1177);

    slider = video_button->GetSliderData(1179);
    slider->value = confSoundChannels;
    video_button->Refresh(1179);

    // The slider has whole minutes; the setting may lie between them
    slider = video_button->GetSliderData(1181);
    slider->value = std::max<int>(slider->min, std::min<int>((confAITimeline + 30000) / 60000, slider->max));
    video_button->Refresh(1181);
}

void UserData::CancelOptions()
{
    _settingsChangeOptions = 0;
    EnvMode = ENVMODE_TITLE;

    SetEngineOptionWidgets();

    video_button->SetText(1172, win3d_name);

    conf3DGuid = win3d_guid;
    conf3DName = win3d_name;

    NC_STACK_button::WidgetState btnState;
    btnState.butID = 1151;
    btnState.state = ((soundFlags & World::SF_INVERTLR) == 0) + 1;
    video_button->SetState(&btnState);

    btnState.state = ((soundFlags & World::SF_CDSOUND) == 0) + 1;
    btnState.butID = 1164;
    video_button->SetState(&btnState);

    btnState.state = ((GFXFlags & World::GFX_FLAG_SKYRENDER) == 0) + 1;
    btnState.butID = 1160;
    video_button->SetState(&btnState);

    btnState.butID = 1166;
    btnState.state = (!IsWindowedFlag()) + 1;
    video_button->SetState(&btnState);

    btnState.butID = 1173;
    btnState.state = (!IsVsyncFlag()) + 1;
    video_button->SetState(&btnState);

    btnState.state = (enemyIndicator == 0) + 1;
    btnState.butID = 1163;
    video_button->SetState(&btnState);

    NC_STACK_button::Slider *tmp = video_button->GetSliderData(1159);
    tmp->value = fxnumber;
    video_button->Refresh(1159);

    tmp = video_button->GetSliderData(1152);
    tmp->value = soundVolume;
    video_button->Refresh(1152);

    tmp = video_button->GetSliderData(1154);
    tmp->value = musicVolume;
    video_button->Refresh(1154);

    video_button->HideScreen();

    if ( d3d_listvw.IsOpen() )
        p_YW->GuiWinClose( &d3d_listvw );

    titel_button->ShowScreen();

    btnState.state = 2;
    btnState.butID = 1172;
    video_button->SetState(&btnState);
}

void  UserData::UpdateSelected3DDevFromList()
{
    std::string name;
    std::string guid;

    const std::vector<GFX::TGFXDeviceInfo> &devices = GFX::Engine.GetDevices();
    
    if ((size_t)d3d_listvw.selectedEntry < devices.size())
    {
        const GFX::TGFXDeviceInfo &dev = devices.at(d3d_listvw.selectedEntry);
        name = dev.Caption();
        guid = dev.guid;
    }

    conf3DName = name;
    conf3DGuid = guid;

    video_button->SetText(1172, name);
}

void UserData::LoadProfile()
{
    if ( diskListActiveElement )
    {
        ProfileList::iterator it = profiles.begin();

        for (int i = 0; i < diskListActiveElement - 1; i++) // check usr->field_1612 - 1
            it++;

        EnvMode = ENVMODE_SINGLEPLAY;
printf("%s, %d\n",__FILE__, __LINE__);
        p_YW->LoadSettings(fmt::sprintf("%s/user.txt", it->name),
                           it->name,
                           World::SDF_ALL,
                           true);
printf("%s, %d\n",__FILE__, __LINE__);
        UserName = it->name;
        userNameDir = it->name;


        diskScreenMode = 0;
        LookForSavedGamesAgain();

        disk_button->HideScreen();

        p_YW->GuiWinClose( &disk_listvw );

        sub_bar_button->ShowScreen();
    }
}

// Deletes what a folder of the game's has, the folders in it too, as a
// profile's replays
void DeleteDirContents(const std::string &path)
{
    std::vector<std::pair<std::string, bool>> entries; // Each name, and whether it's a folder
    FSMgr::DirIter dir = uaOpenDir(path);
    FSMgr::iNode *node;

    while ( dir && dir.getNext(&node) )
    {
        std::string name = node->getName();

        if ( name != "." && name != ".." )
            entries.emplace_back(name, node->getType() == FSMgr::iNode::NTYPE_DIR);
    }

    for ( const auto &entry : entries )
    {
        std::string entryPath = fmt::sprintf("%s/%s", path, entry.first);

        if ( entry.second )
        {
            DeleteDirContents(entryPath);
            uaDeleteDir(entryPath);
        }
        else
        {
            uaDeleteFile(entryPath);
        }
    }
}

void UserData::DeleteProfile()
{
    if ( diskListActiveElement )
    {
        if ( StriCmp(userNameDir, UserName) )
        {

            ProfileList::iterator it = profiles.begin();

            for (int i = 0; i < diskListActiveElement - 1; i++) // check usr->field_1612 - 1
                it++;

            ProfileList::iterator nextIt = std::next(it);

            bool HasElements;

            if ( nextIt != profiles.end() )
                HasElements = true;
            else
            {
                nextIt = std::prev(it);
                HasElements = false;
            }

            std::string dirPath = fmt::sprintf("save:%s", it->name);

            DeleteDirContents(dirPath);

            uaDeleteDir(dirPath);

            profiles.erase(it);

            disk_listvw.numEntries--;
            if ( profiles.empty() )
            {
                diskListActiveElement = 0;
                userNameDir = "NEWUSER";
            }
            else
            {
                if ( !HasElements )
                    diskListActiveElement--;

                userNameDir = nextIt->name;
            }

            userNameDirCursor = userNameDir.size();

            if ( diskListActiveElement )
                disk_listvw.PosOnSelected(diskListActiveElement - 1);

            diskScreenMode = 0;

            disk_button->HideScreen();

            p_YW->GuiWinClose( &disk_listvw );

            if ( diskEnterFromMapSelect )
            {
                EnvMode = ENVMODE_SINGLEPLAY;
                sub_bar_button->ShowScreen();
            }
            else
            {
                EnvMode = ENVMODE_TITLE;
                titel_button->ShowScreen();
            }
        }
    }
}

void UserData::ApplySelectedLanguage()
{
    Engine::StringList::iterator lang = std::next(lang_dlls.begin(), local_listvw.selectedEntry);

    prev_lang = &(*lang);

    if ( prev_lang != default_lang_dll )
    {
        if ( prev_lang )
        {
            default_lang_dll = prev_lang;
            p_YW->ReloadLanguage();
        }
    }

    EnvMode = ENVMODE_TITLE;

    prev_lang = default_lang_dll;

    locale_button->HideScreen();

    p_YW->GuiWinClose( &local_listvw );

    titel_button->ShowScreen();
}

void UserData::ExitFromLanguageMenu()
{
    EnvMode = ENVMODE_TITLE;

    prev_lang = default_lang_dll;

    locale_button->HideScreen();

    p_YW->GuiWinClose( &local_listvw );

    titel_button->ShowScreen();
}


int NC_STACK_ypaworld::IsCheatKeyHit(TInputState *struc, int kkode)
{
    return struc->KbdLastHit == kkode && ( (struc->ClickInf.flag & TClickBoxInf::FLAG_RM_HOLD) || _easyCheatKeys );
}

void UserData::ShowAbout()
{
    titel_button->HideScreen();

    about_button->ShowScreen();

    EnvMode = ENVMODE_ABOUT;
}


int IsValidFileNameChar(char ch)
{
    if (ch == '/' || ch == '\\' || ch == ':' || ch == '*' || ch == '?' || ch == '"' || ch == '<' || ch == '>' || ch == '|')
        return 0;

    return 1;
}




// The confirm dialog's OK: it closes, and what it asked about is done. The
// box asking for an address stays until one is typed.
void UserData::ConfirmDialogOk()
{
    int mode = confirmMode;

    if ( mode == CONFIRM_SERVER_ADDRESS && netAddress.empty() )
        return;

    // A name a level can't have: the box says why instead of what it asks
    if ( mode == CONFIRM_SAVE_LEVEL )
    {
        if ( levelSaveName.empty() )
            return;

        std::string problem = LevelSaveNameProblem();

        if ( !problem.empty() )
        {
            confirmText1 = problem;
            confirm_button->SetText(1302, problem);
            return;
        }
    }

    HideConfirmDialog();

    switch ( mode )
    {
    case 1:
        sub_bar_button->HideScreen();

        envAction.action = EnvAction::ACTION_LOAD;
        envAction.params[0] = 0;
        break;
    case 2:
        StartNetGame();
        break;
    case 3:
        SaveProfile();
        break;
    case 6:
        CreateNewProfile();
        break;
    case 7:
        DeleteSelectedReplay();
        break;
    case CONFIRM_SERVER_ADDRESS:
        ConnectToTypedAddress();
        break;
    case CONFIRM_SAVE_LEVEL:
        SaveLevelAsTyped();
        break;
    case CONFIRM_OVERWRITE_LEVEL:
        SaveLevel();
        break;
    case CONFIRM_DELETE_LEVEL:
        DeleteSelectedCustomLevel();
        break;
    default:
        break;
    }
}

void UserData::ConfirmDialogCancel()
{
    int mode = confirmMode;

    if ( mode == 3 || mode == 6 )
        diskScreenMode = 0;

    HideConfirmDialog();

    if ( mode == CONFIRM_OVERWRITE_LEVEL )
        AskLevelSaveNameAgain();
}

void UserData::GameShellUiHandleInput()
{
    int confirmShown = 0;

    if ( Input->ClickInf.flag & TClickBoxInf::FLAG_BTN_DOWN )
        SFXEngine::SFXe.startSound(&samples1_info, 3);

    UpdateNetwork();

    NC_STACK_button::WidgetState btnState;
    NC_STACK_button::WidgetState enableState;

    enableState.state = 0;
    enableState.butID = 1015;
    sub_bar_button->Disable(&enableState);
    enableState.butID = 1009;
    sub_bar_button->Disable(&enableState);
    enableState.butID = 1022;
    sub_bar_button->Disable(&enableState);
    enableState.butID = 1023;
    sub_bar_button->Disable(&enableState);
    enableState.butID = 1011;
    sub_bar_button->Disable(&enableState);
    enableState.butID = 1019;
    sub_bar_button->Disable(&enableState);
    enableState.butID = 1014;
    sub_bar_button->Disable(&enableState);
    enableState.butID = 1013;
    sub_bar_button->Disable(&enableState);
    enableState.butID = 1020;
    sub_bar_button->Disable(&enableState);

    enableState.butID = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_CUSTOM_LEVELS;
    titel_button->Disable(&enableState);
    enableState.butID = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_OPTIONS;
    titel_button->Disable(&enableState);
    enableState.butID = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_SAVE_LOAD;
    titel_button->Disable(&enableState);
    enableState.butID = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_LANGUAGE;
    titel_button->Disable(&enableState);
    enableState.butID = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_QUIT;
    titel_button->Disable(&enableState);
    enableState.butID = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_SINGLE_PLAYER;
    titel_button->Disable(&enableState);
    enableState.butID = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_REPLAYS;
    titel_button->Disable(&enableState);
    enableState.butID = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_MULTIPLAYER;
    titel_button->Disable(&enableState);

    NC_STACK_button::WidgetPlacement placement;
    placement.ypos = -1;
    placement.width = -1;
    //v394 = -1;
    placement.butID = 1014;
    placement.xpos = 0;
    sub_bar_button->setXYWidth(&placement);

    placement.butID = 1019;
    placement.xpos = p_YW->_screenSize.x - subBarButtonWidth;
    sub_bar_button->setXYWidth(&placement);

    placement.butID = 1011;
    placement.xpos = buttonsSpace + subBarButtonWidth;
    sub_bar_button->setXYWidth(&placement);

    sub_bar_button->SetText(1019,  Locale::Text::GlobMap(Locale::GLOBMAP_GOBACK));

    if ( p_YW->_levelInfo.State != TLevelInfo::STATE_MENU )
    {
        if ( p_YW->_levelInfo.State != TLevelInfo::STATE_DEBRIEFING && !GameIsOver )
        {
            enableState.butID = 1014;
            sub_bar_button->Enable(&enableState);

            placement.butID = 1014;
            placement.xpos = p_YW->_screenSize.x - subBarButtonWidth;
            sub_bar_button->setXYWidth(&placement);

            placement.butID = 1019;
            placement.xpos = 0;
            sub_bar_button->setXYWidth(&placement);

            sub_bar_button->SetText(1019, Locale::Text::Advanced(Locale::ADV_BACK));
        }

        if ( p_YW->_levelInfo.State == TLevelInfo::STATE_DEBRIEFING )
        {
            enableState.butID = 1011;
            sub_bar_button->Enable(&enableState);

            placement.butID = 1011;
            placement.xpos = 0;
            sub_bar_button->setXYWidth(&placement);

            sub_bar_button->SetText(1019, Locale::Text::Advanced(Locale::ADV_CONTINUE));

            // The level's replay, to watch or keep
            if ( !p_YW->_debriefRecording.empty() )
            {
                enableState.butID = 1022;
                sub_bar_button->Enable(&enableState);

                enableState.butID = 1023;
                sub_bar_button->Enable(&enableState);

                if ( p_YW->_debriefReplaySaved )
                {
                    sub_bar_button->SetText(1023, Locale::Text::Title(Locale::TITLE_REPLAYSAVED));
                    enableState.state = 1;
                    sub_bar_button->Disable(&enableState);
                    enableState.state = 0;
                }
                else
                {
                    sub_bar_button->SetText(1023, fmt::sprintf("%s (%s)", Locale::Text::Title(Locale::TITLE_SAVEREPLAY),
                                                               FileSizeText(p_YW->_debriefRecordingSize)));
                }
            }
        }

        enableState.butID = 1019;
        sub_bar_button->Enable(&enableState);

        button_input_button->HideScreen();
        video_button->HideScreen();
        disk_button->HideScreen();
        locale_button->HideScreen();
        network_button->HideScreen();
        replays_button->HideScreen();

        customlevels_button->HideScreen();

        p_YW->GuiWinClose( &input_listview );
        p_YW->GuiWinClose( &disk_listvw );
        p_YW->GuiWinClose( &replays_listvw );
        p_YW->GuiWinClose( &customlevels_listvw );
        p_YW->GuiWinClose( &local_listvw );
        p_YW->GuiWinClose( &network_listvw );
    }
    else if ( EnvMode == ENVMODE_TITLE )
    {
        enableState.butID = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_CUSTOM_LEVELS;
        titel_button->Enable(&enableState);

        enableState.butID = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_OPTIONS;
        titel_button->Enable(&enableState);

        enableState.butID = 1001;
        titel_button->Enable(&enableState);

        enableState.butID = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_LANGUAGE;
        if ( lang_dlls.size() > 1 )
            titel_button->Enable(&enableState);
        else
            titel_button->Disable(&enableState);

        enableState.butID = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_QUIT;
        titel_button->Enable(&enableState);

        enableState.butID = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_REPLAYS;
        titel_button->Enable(&enableState);

        enableState.butID = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_SINGLE_PLAYER;
        titel_button->Enable(&enableState);

        enableState.butID = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_MULTIPLAYER;
        titel_button->Enable(&enableState);
    }
    else if ( EnvMode == ENVMODE_SINGLEPLAY || EnvMode == ENVMODE_TUTORIAL )
    {
        if ( !sgmSaveExist )
        {
            if ( HasSaveGame(UserName) )
                sgmSaveExist = 1;
            else
                sgmSaveExist = 2; // No, and We check it, so do not check it twice
        }

        if ( sgmSaveExist == 1 )
        {
            enableState.butID = 1015;
            sub_bar_button->Enable(&enableState);
        }

        if ( UnfinishedLevel() )
        {
            enableState.butID = 1009;
            sub_bar_button->Enable(&enableState);
        }

        enableState.butID = 1019;
        sub_bar_button->Enable(&enableState);

        enableState.butID = 1020;
        sub_bar_button->Enable(&enableState);
    }

    if ( confirmMode )
        confirmShown = 1;

    // The box asking for a server's address takes what's typed
    if ( confirmMode == CONFIRM_SERVER_ADDRESS )
    {
        EditTypedText(Input, netAddress, netAddressCurPos, AddressMaxSize);

        if ( Input->KbdLastHit == Input::KC_V && Input::Engine.GetKeyState(Input::KC_CTRL) )
            PasteAddress(netAddress, netAddressCurPos);

        confirm_button->SetText(1303, WithCursor(netAddress, netAddressCurPos));
    }

    // The box asking for a level's name takes what a name has: letters
    // made lowercase, a space or a hyphen as _
    if ( confirmMode == CONFIRM_SAVE_LEVEL )
    {
        uint8_t c = Input->chr;

        if ( c >= 'A' && c <= 'Z' )
            Input->chr = c - 'A' + 'a';
        else if ( c == ' ' || c == '-' )
            Input->chr = '_';
        else if ( !((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_') )
            Input->chr = 0;

        EditTypedText(Input, levelSaveName, levelSaveCurPos, World::LevelIdentifierMax);
        confirm_button->SetText(1303, WithCursor(levelSaveName, levelSaveCurPos, '|'));
    }

    NC_STACK_button::ResCode r = confirm_button->ProcessWidgetsEvents(Input);

    if ( r )
    {
        if ( r.btn )
            ShowToolTip(r.btn);

        if ( r.code == 1350 ) // OK
            ConfirmDialogOk();
        else if ( r.code == 1351 ) // Cancel
            ConfirmDialogCancel();
    }

    if ( confirmMode )
    {
        if ( Input->HotKeyID == 24 )
            ConfirmDialogCancel();

        if ( Input->KbdLastHit == Input::KC_RETURN )
            ConfirmDialogOk();
    }

    if ( confirmShown )
    {
        Input->ClickInf.flag = 0;
        Input->KbdLastHit = Input::KC_NONE;
        Input->KbdLastDown = Input::KC_NONE;
        Input->chr = 0;
        Input->HotKeyID = -1;
    }    

    if ( EnvMode == ENVMODE_TITLE && Input->HotKeyID == 43 )
        p_YW->_helpURL = Locale::Text::Help(Locale::HELP_MAIN);

    r = titel_button->ProcessWidgetsEvents(Input);

    if ( r )
    {
        if ( r.btn )
            ShowToolTip(r.btn);

        if ( r.code == UIWidgets::MAIN_MENU_EVENT_IDS::BTN_SAVE_LOAD_UP )
        {
            ShowSaveLoadMenu();
            diskEnterFromMapSelect = false;
        }
        else if ( r.code == UIWidgets::MAIN_MENU_EVENT_IDS::BTN_OPTIONS_UP )
        {
            ShowOptionsMenu();
        }
        else if ( r.code == UIWidgets::MAIN_MENU_EVENT_IDS::BTN_CUSTOM_LEVELS_UP )
        {
            ShowCustomLevels();
        }
        else if ( r.code == UIWidgets::MAIN_MENU_EVENT_IDS::BTN_LANGUAGE_UP )
        {
            ShowLanguageMenu();
        }
        else if ( r.code == UIWidgets::MAIN_MENU_EVENT_IDS::BTN_QUIT_UP )
        {
            titel_button->HideScreen();

            envAction.action = EnvAction::ACTION_QUIT;
            SFXEngine::SFXe.startSound(&samples1_info, 4);
        }
        else if ( r.code == UIWidgets::MAIN_MENU_EVENT_IDS::BTN_MULTIPLAYER_UP )
        {
            GameShellUiOpenNetwork();
        }

        else if ( r.code == UIWidgets::MAIN_MENU_EVENT_IDS::BTN_SINGLE_PLAYER_UP )
        {
            sub_bar_button->ShowScreen();

            titel_button->HideScreen();

            EnvMode = ENVMODE_SINGLEPLAY;
        }
        else if ( r.code == UIWidgets::MAIN_MENU_EVENT_IDS::BTN_REPLAYS_UP )
        {
            ShowReplays();
        }
    }

    if ( (EnvMode == ENVMODE_SINGLEPLAY || EnvMode == ENVMODE_TUTORIAL) && Input->HotKeyID == 24 )
    {
        if ( p_YW->_levelInfo.State != TLevelInfo::STATE_MENU )
        {
            CancelBriefing(p_YW);
            if ( p_YW->_preferences & World::PREF_CDMUSICDISABLE )
            {
                SFXEngine::SFXe.StopMusicTrack();
                if ( shelltrack )
                {
                    SFXEngine::SFXe.SetMusicTrack(shelltrack, shelltrack__adv.min_delay, shelltrack__adv.max_delay);
                    SFXEngine::SFXe.PlayMusicTrack();
                }
            }
            if ( returnToTitle )
                yw_returnToTitle();
        }
        else
        {
            sub_bar_button->HideScreen();

            titel_button->ShowScreen();

            EnvMode = ENVMODE_TITLE;
        }
    }

    r = sub_bar_button->ProcessWidgetsEvents(Input);

    if ( r )
    {
        if ( r.btn )
            ShowToolTip(r.btn);
        switch ( r.code )
        {
        case 1013:
            if ( p_YW->_levelInfo.State != TLevelInfo::STATE_MENU )
            {
                CancelBriefing(p_YW);
                if ( p_YW->_preferences & World::PREF_CDMUSICDISABLE )
                {
                    SFXEngine::SFXe.StopMusicTrack();
                    if ( shelltrack )
                    {
                        SFXEngine::SFXe.SetMusicTrack(shelltrack, shelltrack__adv.min_delay, shelltrack__adv.max_delay);
                        SFXEngine::SFXe.PlayMusicTrack();
                    }
                }
                if ( returnToTitle )
                    yw_returnToTitle();
            }
            else
            {
                sub_bar_button->HideScreen();

                titel_button->ShowScreen();

                EnvMode = ENVMODE_TITLE;
            }
            break;

        case 1019:
        {
            sub_bar_button->HideScreen();

            BriefRequestPlayLevel(p_YW);
        }
        break;

        case 1021:
            if ( IsSaveGameOutdated() )
            {
                ShowConfirmDialog(1, Locale::Text::Advanced(Locale::ADV_WANTTOLOAD)
                            , Locale::Text::Advanced(Locale::ADV_DISCARDPROGRESS), 0);
            }
            else
            {
                ShowConfirmDialog(1, Locale::Text::Advanced(Locale::ADV_RLYLOAD)
                            , Locale::Text::Advanced(Locale::ADV_2440), 0);
            }
            break;

        case 1016:
            BriefRestart(p_YW);
            break;

        case 1020:
            BriefFastForward(p_YW);
            break;

        case 1026:
            ShowSaveLoadMenu();
            diskEnterFromMapSelect = true;
            break;

        case 1027: // Continue
            ContinueGame();
            break;

        case 1028: // View Replay
            replayToView = p_YW->_debriefRecording;
            replayFromDebriefing = true;
            envAction.action = EnvAction::ACTION_VIEW_REPLAY;
            break;

        case 1029: // Save Replay
            SaveDebriefReplay();
            break;

        default:
            break;
        }
    }

    if ( EnvMode == ENVMODE_INPUT )
    {
        if ( !keyCatchMode && Input->HotKeyID == 43 )
            p_YW->_helpURL = Locale::Text::Help(Locale::HELP_INPUTCONF);

        if ( Input->KbdLastHit != Input::KC_NONE )
        {
            if ( keyCatchMode )
            {
                input_listview.listFlags &= ~GuiList::GLIST_FLAG_KEYB_INPUT;

                if ( !Input::Engine.KeyTitle.at( Input->KbdLastHit ).empty() )
                {
                    if ( confFirstKey )
                    {
                        InputConfig[inpListActiveElement].PKeyCode = Input->KbdLastHit;

                        if ( InputConfig[inpListActiveElement].Type == World::INPUT_BIND_TYPE_SLIDER )
                            confFirstKey = false;

                        keyCatchMode = false;
                        InputConfig[inpListActiveElement].SetFlags = 0;
                    }
                    else
                    {
                        InputConfig[inpListActiveElement].NKeyCode = Input->KbdLastHit;
                        InputConfig[inpListActiveElement].SetFlags &= ~TInputConf::IF_SECOND;
                        confFirstKey = true;
                    }
                }
                Input->KbdLastHit = Input::KC_NONE;
            }
            else
            {
                input_listview.listFlags |= GuiList::GLIST_FLAG_KEYB_INPUT;

                if ( Input->KbdLastHit == Input::KC_BACKSPACE  || Input->KbdLastHit == Input::KC_DELETE)
                {
                    if (InputConfig[inpListActiveElement].Type != World::INPUT_BIND_TYPE_SLIDER)
                        InputConfig[inpListActiveElement].PKeyCode = 0;
                }
                else if ( Input->KbdLastHit == Input::KC_RETURN )
                {
                                printf("Line = %d\n", __LINE__);

                    InputConfig[inpListActiveElement].SetFlags = (TInputConf::IF_FIRST | TInputConf::IF_SECOND);
                    keyCatchMode = true;
                    if ( InputConfig[inpListActiveElement].Type == World::INPUT_BIND_TYPE_SLIDER )
                        confFirstKey = false;
                }
                else if ( Input->KbdLastHit == Input::KC_ESCAPE )
                {
                    InputPageCancel();

                    // Back on the options, which Esc would cancel too
                    Input->KbdLastHit = Input::KC_NONE;
                }
            }
        }
    }

    if ( InputConfig[inpListActiveElement].Type == World::INPUT_BIND_TYPE_SLIDER )
    {
        enableState.state = 0;
        enableState.butID = 1056;
        button_input_button->Disable(&enableState);
    }
    else
    {
        enableState.state = 0;
        enableState.butID = 1056;
        button_input_button->Enable(&enableState);
    }

    r = button_input_button->ProcessWidgetsEvents(Input);

    if ( r )
    {
        if ( r.btn )
            ShowToolTip(r.btn);

        if (r.code == 1050)
        {
            confJoystickEnabled = true;
            inputChangedParts |= ICHG_JOYSTICK;
        }
        else if (r.code == 1051)
        {
            confJoystickEnabled = false;
            inputChangedParts |= ICHG_JOYSTICK;
        }
        else if (r.code == 1052) // on OK press
        {
            if ( inputChangedParts & ICHG_JOYSTICK )
            {
                joystickEnabled = confJoystickEnabled;
                if ( confJoystickEnabled )
                    p_YW->_preferences &= ~World::PREF_JOYDISABLE;
                else
                    p_YW->_preferences |= World::PREF_JOYDISABLE;
            }

            if ( inputChangedParts & ICHG_ALTJOYSTICK )
            {
                altJoystickEnabled = confAltJoystickEnabled;
                if ( confAltJoystickEnabled )
                    p_YW->_preferences |= World::PREF_ALTJOYSTICK;
                else
                    p_YW->_preferences &= ~World::PREF_ALTJOYSTICK;
            }

            if ( inputChangedParts & ICHG_FORCEFEEDBACK )
            {
                if ( confFFEnabled )
                    p_YW->_preferences &= ~World::PREF_FFDISABLE;
                else
                    p_YW->_preferences |= World::PREF_FFDISABLE;
            }

            inputChangedParts = 0;
            ReloadAllInputs();
            InputConfCopyToBackup();

            CloseInputSettings();
        }
        else if (r.code == 1053)
        {
            InputConfigRestoreDefault();
        }
        else if (r.code == 1054)
        {
            InputPageCancel();
        }
        else if ( r.code == 1055 )
        {
            confFFEnabled = false;
            inputChangedParts |= ICHG_FORCEFEEDBACK;
        }
        else if ( r.code == 1056 )
        {
            confFFEnabled = true;
            inputChangedParts |= ICHG_FORCEFEEDBACK;
        }
        else if ( r.code == 1057 )
        {
            InputConfig[ inpListActiveElement ].PKeyCode = 0;
        }
        else if ( r.code == 1058 )
        {
            confAltJoystickEnabled = true;
            inputChangedParts |= ICHG_ALTJOYSTICK;
        }
        else if ( r.code == 1059 )
        {
            confAltJoystickEnabled = false;
            inputChangedParts |= ICHG_ALTJOYSTICK;
        }
        else if ( r.code == 1250 )
        {
            p_YW->_helpURL = Locale::Text::Help(Locale::HELP_INPUTCONF);
            keyCatchMode = false;
        }
    }

    if ( EnvMode == ENVMODE_INPUT )
    {
        input_listview.InputHandle(p_YW, Input);

        inpListActiveElement = input_listview.selectedEntry + 1;

        if ( input_listview.listFlags & GuiList::GLIST_FLAG_IN_SELECT )
        {
            InputConfig[ inpListActiveElement ].SetFlags = 0;
            confFirstKey = true;
            keyCatchMode = false;
        }
        input_listview.Formate(p_YW);
    }

    if ( EnvMode == ENVMODE_SETTINGS )
    {
        if ( Input->KbdLastHit == Input::KC_RETURN )
        {
            if ( d3d_listvw.IsClosed() )
                ApplyOptions();
        }
        else if ( Input->KbdLastHit == Input::KC_ESCAPE )
        {
            CancelOptions();
            EnvMode = ENVMODE_TITLE;
        }
        if ( Input->HotKeyID == 43 )
            p_YW->_helpURL = Locale::Text::Help(Locale::HELP_SETTINGS);
    }


    r = video_button->ProcessWidgetsEvents(Input);

    if ( r )
    {
        if ( r.btn )
            ShowToolTip(r.btn);

        if ( r.code == 1106 )
        {
            _settingsChangeOptions |= 8;
            confGFXFlags |= World::GFX_FLAG_SKYRENDER;
        }
        else if ( r.code == 1107 )
        {
            confGFXFlags &= ~World::GFX_FLAG_SKYRENDER;
            _settingsChangeOptions |= 8;
        }
        else if ( r.code == 1108 )
        {
            _settingsChangeOptions |= 0x40;
        }
        else if ( r.code == 1111 )
        {
            _settingsChangeOptions |= 2;
            confSoundFlags &= ~World::SF_INVERTLR;
        }
        else if ( r.code == 1112 )
        {
            confSoundFlags |= World::SF_INVERTLR;
            _settingsChangeOptions |= 2;
        }
        else if ( r.code == 1115 )
        {
            SFXEngine::SFXe.startSound(&samples1_info, 0);
            _settingsChangeOptions |= 0x80;
        }
        else if ( r.code == 1117 )
        {
            SFXEngine::SFXe.stopSound(&samples1_info, 0);
        }
        else if ( r.code == 1118 )
        {
            _settingsChangeOptions |= 0x100;
        }
        else if ( r.code == 1124 )
        {
            ApplyOptions();
        }
        else if ( r.code == 1125 ) // Options CANCEL
        {
            CancelOptions();
        }
        else if ( r.code == 1126 )
        {
            confEnemyIndicator = true;
            _settingsChangeOptions |= 0x20;
        }
        else if ( r.code == 1127 )
        {
            confEnemyIndicator = false;
            _settingsChangeOptions |= 0x20;
        }
        else if ( r.code == 1128 )
        {
            _settingsChangeOptions |= 0x200;
            confSoundFlags |= World::SF_CDSOUND;
        }
        else if ( r.code == 1129 )
        {
            confSoundFlags &= ~World::SF_CDSOUND;
            _settingsChangeOptions |= 0x200;
        }
        else if ( r.code == 1130 )
        {
            _settingsChangeOptions |= 0x400;
            confGFXFlags |= World::GFX_FLAG_WINDOWED;
        }
        else if ( r.code == 1131 )
        {
            confGFXFlags &= ~World::GFX_FLAG_WINDOWED;
            _settingsChangeOptions |= 0x400;
        }
        else if ( r.code == 1136 )
        {
            confGFXFlags |= World::GFX_FLAG_VSYNC;
            _settingsChangeOptions |= 0x2000;
        }
        else if ( r.code == 1137 )
        {
            confGFXFlags &= ~World::GFX_FLAG_VSYNC;
            _settingsChangeOptions |= 0x2000;
        }
        else if ( r.code == 1138 || r.code == 1139 )
        {
            confFiltering = (r.code == 1138);
            _settingsChangeOptions |= OPT_CHG_FILTERING;
        }
        else if ( r.code == 1140 || r.code == 1141 )
        {
            confMovies = (r.code == 1140);
            _settingsChangeOptions |= OPT_CHG_MOVIES;
        }
        else if ( r.code == 1144 )
        {
            _settingsChangeOptions |= OPT_CHG_MAXFPS;
        }
        else if ( r.code == 1145 )
        {
            _settingsChangeOptions |= OPT_CHG_CHANNELS;
        }
        else if ( r.code == 1146 )
        {
            _settingsChangeOptions |= OPT_CHG_AITIMELINE;
        }
        else if ( r.code == 1147 )
        {
            ShowInputSettings();
        }
        else if ( r.code == 1134 )
        {
            p_YW->GuiWinOpen( &d3d_listvw );
            SFXEngine::SFXe.startSound(&samples1_info, 7);

            Input->ClickInf.flag &= ~TClickBoxInf::FLAG_LM_DOWN;
        }
        else if ( r.code == 1135 )
        {
            p_YW->GuiWinClose( &d3d_listvw );
        }
        else if ( r.code == 1250 )
            p_YW->_helpURL = Locale::Text::Help(Locale::HELP_SETTINGS);
    }

    if ( EnvMode == ENVMODE_SETTINGS && d3d_listvw.IsOpen() )
    {
        d3d_listvw.InputHandle(p_YW, Input);

        if ( d3d_listvw.listFlags & GuiList::GLIST_FLAG_SEL_DONE )
        {
            _settingsChangeOptions |= 0x1000;
            
            UpdateSelected3DDevFromList();
        }

        if ( d3d_listvw.IsClosed() )
        {
            btnState.state = 2;
            btnState.butID = 1172;

            video_button->SetState(&btnState);
        }

        d3d_listvw.Formate(p_YW);
    }

    NC_STACK_button::Slider *slider = video_button->GetSliderData(1159);
    
    video_button->SetText(1158, fmt::sprintf("%d", slider->value));
    confFxNumber = slider->value;

    slider = video_button->GetSliderData(1152);

    video_button->SetText(1153, fmt::sprintf("%d", slider->value));
    confSoundVolume = slider->value;

    SFXEngine::SFXe.setMasterVolume(confSoundVolume);

    slider = video_button->GetSliderData(1154);

    video_button->SetText(1155, fmt::sprintf("%d", slider->value));
    confMusicVolume = slider->value;

    SFXEngine::SFXe.SetMusicVolume(confMusicVolume);

    // The frame rate limit and the AI timeline show their setting, which
    // may lie between the sliders' steps, until their slider is moved.
    slider = video_button->GetSliderData(1177);
    if ( _settingsChangeOptions & OPT_CHG_MAXFPS )
        confMaxFps = FpsLimits.at(slider->value);
    video_button->SetText(1178, FpsLimitText(confMaxFps));

    slider = video_button->GetSliderData(1179);
    confSoundChannels = slider->value;
    video_button->SetText(1180, fmt::sprintf("%d", confSoundChannels));

    slider = video_button->GetSliderData(1181);
    if ( _settingsChangeOptions & OPT_CHG_AITIMELINE )
        confAITimeline = slider->value * 60000;
    video_button->SetText(1182, AITimelineText(confAITimeline));

    if ( EnvMode == ENVMODE_REPLAYS )
        ReplaysUiHandleInput();

    if ( EnvMode == ENVMODE_CUSTOMLEVELS )
        CustomLevelsUiHandleInput();

    if ( EnvMode == ENVMODE_SELPLAYER ) //Load/Save
    {
        if ( Input->KbdLastHit != Input::KC_NONE || Input->chr )
        {
            if ( diskScreenMode )
            {
                if ( Input->KbdLastHit == Input::KC_BACKSPACE )
                {
                    if ( userNameDirCursor > 0 )
                    {
                        userNameDir.erase( userNameDirCursor - 1, 1 );
                        userNameDirCursor--;
                    }
                }
                else if ( Input->KbdLastHit == Input::KC_RETURN )
                {
                                printf("Line = %d\n", __LINE__);

                    switch ( diskScreenMode )
                    {
                    case 1:
                        if ( diskListActiveElement )
                        {
                            ShowConfirmDialog(3, Locale::Text::Advanced(Locale::ADV_WANTOVERWRITE)
                                        , Locale::Text::Advanced(Locale::ADV_EXISTSAVEDGAME), 0);
                        }
                        else if (userNameDir.size() > 0)
                        {
                            SaveProfile();
                        }
                        break;

                    case 2:
                        LoadProfile();
                        break;

                    case 3:
                        if ( diskListActiveElement )
                        {
                            ShowConfirmDialog(6, Locale::Text::Advanced(Locale::ADV_WANTOVERWRITE)
                                        , Locale::Text::Advanced(Locale::ADV_EXISTSAVEDGAME), 0);
                        }
                        else if (userNameDir.size() > 0)
                        {
                            CreateNewProfile();
                        }
                        break;

                    case 4:
                        DeleteProfile();
                        break;

                    default:
                        break;
                    }
                }
                else if ( Input->KbdLastHit == Input::KC_ESCAPE )
                {
                    diskScreenMode = 0;
                }
                else if ( Input->KbdLastHit == Input::KC_LEFT )
                {
                    if ( userNameDirCursor > 0 )
                        userNameDirCursor--;
                }
                else if ( Input->KbdLastHit == Input::KC_RIGHT )
                {
                    if ( userNameDirCursor < (int)userNameDir.size() )
                        userNameDirCursor++;
                }
                else if ( Input->KbdLastHit == Input::KC_DELETE )
                {
                    if ( userNameDirCursor < (int)userNameDir.size() )
                        userNameDir.erase(userNameDirCursor, 1);
                }

                if ( userNameDir.size() < 32 )
                {
                    if ( Input->chr >= ' ' )
                    {
                        if ( IsValidFileNameChar(Input->chr) )
                        {
                            userNameDir.insert(userNameDirCursor, 1, Input->chr);
                            userNameDirCursor++;
                        }
                    }
                }
            }
            else
            {
                if ( Input->KbdLastHit == Input::KC_ESCAPE )
                    CloseSaveLoadMenu();

                if ( Input->HotKeyID == 43 )
                    p_YW->_helpURL = Locale::Text::Help(Locale::HELP_SAVEGAME);

            }

            if ( diskListActiveElement )
                disk_listvw.PosOnSelected(diskListActiveElement - 1);
        }
    }


    diskListActiveElement = 0;
    int profileIdx = 1;

    for ( ProfileList::iterator it = profiles.begin(); it != profiles.end(); it++)
    {
        if ( !StriCmp(it->name, userNameDir) )
        {
            diskListActiveElement = profileIdx;
            break;
        }
        profileIdx++;
    }

    r = disk_button->ProcessWidgetsEvents(Input);

    if ( r )
    {
        if ( r.btn )
            ShowToolTip(r.btn);

        if ( r.code == 103 )
        {
            CloseSaveLoadMenu();
        }
        else if ( r.code == 1160 )
        {
            diskScreenMode = 2;

            if ( !diskListActiveElement )
            {
                userNameDir = Locale::Text::Dialogs(Locale::DLG_P_UNNAMED);
            }
            
            userNameDirCursor = userNameDir.size();
                        
            disk_button->SetText(1100, userNameDir + 'h');
        }
        else if ( r.code == 1161 )
        {
            diskScreenMode = 4;
            if ( !diskListActiveElement )
            {
                userNameDir = Locale::Text::Dialogs(Locale::DLG_P_UNNAMED);
            }
            
            userNameDirCursor = userNameDir.size();

            disk_button->SetText(1100, userNameDir + 'h');
        }
        else if ( r.code == 1162 )
        {
            diskScreenMode = 3;

            std::string tmp = Locale::Text::Dialogs(Locale::DLG_P_UNNAMED);

            int maxN = 0;

            for (ProfileList::iterator it = profiles.begin(); it != profiles.end(); it++)
            {
                if ( !StriCmp(tmp, it->name.substr(0, tmp.size())) )
                {
                    int n = std::stoi( it->name.substr(tmp.size()) );

                    if ( n > maxN )
                        maxN = n;
                }
            }

            userNameDir = fmt::sprintf("%s%d", tmp, maxN + 1);
            
            userNameDirCursor = userNameDir.size();

            disk_button->SetText(1100, userNameDir + 'h');
        }
        else if ( r.code == 1163 )
        {
            diskScreenMode = 1;
            if ( !diskListActiveElement )
            {
                userNameDir = Locale::Text::Dialogs(Locale::DLG_P_UNNAMED);
            }

            userNameDirCursor = userNameDir.size();

            disk_button->SetText(1100, userNameDir + 'h');
        }
        else if ( r.code == 1164)
        {
            switch ( diskScreenMode )
            {
            case 1:
                if ( diskListActiveElement )
                {
                    ShowConfirmDialog(3, Locale::Text::Advanced(Locale::ADV_WANTOVERWRITE)
                                , Locale::Text::Advanced(Locale::ADV_EXISTSAVEDGAME), 0);
                }
                else
                {
                    SaveProfile();
                }
                break;
            case 2:
                LoadProfile();
                break;
            case 3:
                if ( diskListActiveElement )
                {
                    ShowConfirmDialog(6, Locale::Text::Advanced(Locale::ADV_WANTOVERWRITE)
                                , Locale::Text::Advanced(Locale::ADV_EXISTSAVEDGAME), 0);
                }
                else
                {
                    CreateNewProfile();
                }
                break;
            case 4:
                DeleteProfile();
                break;
            default:
                break;
            }
        }
        else if (r.code == 1165)
        {
            if ( diskScreenMode )
            {
                diskScreenMode = 0;
            }
            else
                CloseSaveLoadMenu();
        }
        else if (r.code == 1250)
        {
            p_YW->_helpURL = Locale::Text::Help(Locale::HELP_SAVEGAME);
            diskScreenMode = 0;
        }
    }

    if ( EnvMode == ENVMODE_SELPLAYER ) // Multiplayer
    {
        disk_listvw.InputHandle(p_YW, Input);

        if ( disk_listvw.listFlags & GuiList::GLIST_FLAG_IN_SELECT || Input->KbdLastHit == Input::KC_UP || Input->KbdLastHit == Input::KC_DOWN )
        {
            diskListActiveElement = disk_listvw.selectedEntry + 1;

            if ( diskListActiveElement < 1 )
                diskListActiveElement = 1;

            if ( diskListActiveElement > disk_listvw.numEntries  )
                diskListActiveElement = disk_listvw.numEntries;


            ProfileList::iterator it = profiles.begin();

            for (int i = 0; i < diskListActiveElement - 1; i++) // check field_1612 - 1
            {
                if ( it == profiles.end() )
                {
                    diskListActiveElement = 0;
                    break;
                }

                it++;
            }

            if (it != profiles.end())
            {
                userNameDir = it->name;
                userNameDirCursor = userNameDir.size();
            }
        }
        disk_listvw.Formate(p_YW);
    }

    if ( diskScreenMode )
    {
        enableState.butID = 1105;
        disk_button->Enable(&enableState);

        enableState.state = 0;
        enableState.butID = 1104;
        disk_button->Disable(&enableState);

        enableState.butID = 1101;
        disk_button->Disable(&enableState);

        enableState.butID = 1102;
        disk_button->Disable(&enableState);

        enableState.butID = 1103;
        disk_button->Disable(&enableState);

        enableState.butID = 1100;
        disk_button->Disable(&enableState);

        if ( diskScreenMode == 4 )
        {
            enableState.state = 0;
            enableState.butID = 1105;

            if ( !diskListActiveElement || !StriCmp(userNameDir, UserName) )
                disk_button->Disable(&enableState);
            else
                disk_button->Enable(&enableState);
        }

        if ( diskScreenMode == 2 && !diskListActiveElement )
        {
            enableState.state = 0;
            enableState.butID = 1105;
            disk_button->Disable(&enableState);
        }

        if ( diskScreenMode == 1 || diskScreenMode == 3 )
        {
            enableState.butID = 1100;
            disk_button->Enable(&enableState);
        }

        std::string tmp = userNameDir;
        tmp.insert(userNameDirCursor, 1, '_');
        
        disk_button->SetText(1100, tmp);
    }
    else
    {
        enableState.state = 0;
        enableState.butID = 1105;
        disk_button->Disable(&enableState);

        enableState.butID = 1104;
        disk_button->Enable(&enableState);

        enableState.butID = 1101;
        disk_button->Enable(&enableState);

        enableState.butID = 1103;
        disk_button->Enable(&enableState);

        enableState.butID = 1100;
        disk_button->Disable(&enableState);

        enableState.butID = 1102;
        if ( !StriCmp(userNameDir, UserName) )
            disk_button->Disable(&enableState);
        else
            disk_button->Enable(&enableState);

        disk_button->SetText(1100, userNameDir);
    }

    if ( EnvMode == ENVMODE_SELLOCALE )
    {

        if ( Input->KbdLastHit == Input::KC_RETURN )
        {
                        printf("Line = %d\n", __LINE__);

            ApplySelectedLanguage();
        }
        else if ( Input->KbdLastHit == Input::KC_ESCAPE )
        {
            ExitFromLanguageMenu();
        }

        if ( Input->HotKeyID == 43 )
            p_YW->_helpURL = Locale::Text::Help(Locale::HELP_LOCALE);
    }


    r = locale_button->ProcessWidgetsEvents(Input);

    if (r)
    {
        if ( r.btn )
            ShowToolTip(r.btn);

        if ( r.code == 103 )
        {
            ExitFromLanguageMenu();
        }
        else if ( r.code == 1250 )
        {
            p_YW->_helpURL = Locale::Text::Help(Locale::HELP_LOCALE);
        }
        else if ( r.code == 1300 )
        {
            ApplySelectedLanguage();
        }
        else if ( r.code == 1301 )
        {
            ExitFromLanguageMenu();
        }
    }

    if ( EnvMode == ENVMODE_SELLOCALE ) //Locale
    {
        local_listvw.InputHandle(p_YW, Input);

        if ( local_listvw.listFlags & GuiList::GLIST_FLAG_IN_SELECT )
        {
            Engine::StringList::iterator it = std::next(lang_dlls.begin(), local_listvw.selectedEntry);

            prev_lang = &(*it);
        }

        local_listvw.Formate(p_YW);
    }

    r = about_button->ProcessWidgetsEvents(Input);

    if ( r )
    {
        if ( r.code == 103 )
        {
            EnvMode = ENVMODE_TITLE;

            about_button->HideScreen();
        }
    }

    if ( EnvMode == ENVMODE_ABOUT )
    {
        if ( Input->KbdLastHit == Input::KC_RETURN || Input->KbdLastHit == Input::KC_ESCAPE )
        {
                        printf("Line = %d\n", __LINE__);

            EnvMode = ENVMODE_TITLE;

            about_button->HideScreen();

            titel_button->ShowScreen();
        }
    }

    if ( EnvMode == ENVMODE_TITLE )
    {
        if ( aboutDlgKeyCount && GlobalTime - aboutDlgLastKeyTime >= 700 )
        {
            aboutDlgKeyCount = 0;
        }
        else
        {
            switch ( aboutDlgKeyCount )
            {
            case 0:
                if ( p_YW->IsCheatKeyHit(Input, Input::KC_A) ) // VK_A
                {
                    aboutDlgLastKeyTime = GlobalTime;
                    aboutDlgKeyCount++;
                }
                else
                {
                    if ( Input->KbdLastHit != Input::KC_NONE )
                        aboutDlgKeyCount = 0;
                }
                break;

            case 1:
                if ( p_YW->IsCheatKeyHit(Input, Input::KC_M) )
                {
                    aboutDlgLastKeyTime = GlobalTime;
                    aboutDlgKeyCount++;
                }
                else
                {
                    if ( Input->KbdLastHit != Input::KC_NONE )
                        aboutDlgKeyCount = 0;
                }
                break;

            case 2:
                if ( p_YW->IsCheatKeyHit(Input, Input::KC_O) )
                {
                    aboutDlgLastKeyTime = GlobalTime;
                    aboutDlgKeyCount++;
                }
                else
                {
                    if ( Input->KbdLastHit != Input::KC_NONE )
                        aboutDlgKeyCount = 0;
                }
                break;

            case 3:
                if ( p_YW->IsCheatKeyHit(Input, Input::KC_K) )
                {
                    ShowAbout();
                    SFXEngine::SFXe.startSound(&samples1_info, World::SOUND_ID_SECRET);
                }
                else
                {
                    if ( Input->KbdLastHit != Input::KC_NONE )
                        aboutDlgKeyCount = 0;
                }
                break;
            default:
                break;
            }
        }
    }
    else
    {
        aboutDlgKeyCount = 0;
    }

    switch ( netSelMode )
    {
    case NETSCREEN_SERVERS:
        nInputMode = 1;
        network_listvw.maxShownEntries = 12;
        netListY = 4.5 * (p_YW->_fontH + vertMenuSpace); // Under the call sign
        UpdateServerList();
        break;
    case NETSCREEN_CHOOSE_MAP:
        nInputMode = 0;
        network_listvw.maxShownEntries = 12;
        netListY = 3 * (p_YW->_fontH + vertMenuSpace);
        break;
    case NETSCREEN_INSESSION:
        nInputMode = 1;
        network_listvw.maxShownEntries = 6;
        netListY = p_YW->_fontH * 9.5 + 2 * vertMenuSpace;
        break;
    default:
        break;
    }

    r = network_button->ProcessWidgetsEvents(Input);

    if ( r )
    {
        if ( r.btn )
            ShowToolTip(r.btn);

        if ( r.code == UIWidgets::NETWORK_MENU_EVENT_IDS::BTN_CANCEL_UP )
        {
            // From the list of games to the title menu, from the level to
            // host or a lobby back to the list
            if ( netSelMode == NETSCREEN_SERVERS )
                ExitFromNetworkToMain();
            else
                BackToServerList();
        }
        else if ( r.code == 1204 )
        {
            LobbyChooseFaction(World::OWNER_RESIST);
        }
        else if ( r.code == 1205 )
        {
            LobbyChooseFaction(World::OWNER_GHOR);
        }
        else if ( r.code == 1206 )
        {
            LobbyChooseFaction(World::OWNER_MYKO);
        }
        else if ( r.code == 1207 )
        {
            LobbyChooseFaction(World::OWNER_TAER);
        }

        switch ( netSelMode )
        {
        case NETSCREEN_SERVERS:
            switch ( r.code )
            {
            case UIWidgets::NETWORK_MENU_EVENT_IDS::BTN_NEXT_UP:
                JoinSelectedServer();
                break;
            case UIWidgets::NETWORK_MENU_EVENT_IDS::BTN_CONNECT_IP_UP:
                ShowAddressBox();
                break;
            case UIWidgets::NETWORK_MENU_EVENT_IDS::BTN_REFRESH_UP:
                RefreshServerList();
                break;
            case UIWidgets::NETWORK_MENU_EVENT_IDS::BTN_CREATE_SERVER_UP:
                CreateServer();
                break;
            default:
                break;
            }
            break;

        case NETSCREEN_CHOOSE_MAP:
            if ( r.code == 1200 )
            {
                AfterMapChoose();
            }
            else if ( r.code == 1250 )
            {
                p_YW->_helpURL = Locale::Text::Help(Locale::HELP_NETSELLVL);
            }
            break;

        case NETSCREEN_INSESSION:
            if ( r.code == 1200 )
            {
                // Alone, the host is asked first
                if ( isHost && netClient && netClient->GetLobby().Members.size() <= 1 )
                    ShowConfirmDialog(2, Locale::Text::Advanced(Locale::ADV_WANTSTART), Locale::Text::Advanced(Locale::ADV_NETALONE), 0);
                else
                    StartNetGame();
            }
            else if ( r.code == 1203 )
            {
                // The last choice: to watch, or a faction without an icon
                LobbyCycleOtherChoice();
            }
            else if ( r.code == 1208 )
            {
                LobbySetReady(true);
            }
            else if ( r.code == 1209 )
            {
                LobbySetReady(false);
            }
            else if ( r.code == 1210 )
            {
                LobbySendChat();
            }
            else if ( r.code == 1250 )
            {
                p_YW->_helpURL = Locale::Text::Help(Locale::HELP_NETSTRTSCR);
            }
            break;
        default:
            break;
        }
    }

    if ( EnvMode == ENVMODE_NETPLAY )
    {
        int netBtnY = network_button->getBTN_y();

        network_listvw.y = netListY + netBtnY;

        network_listvw.InputHandle(p_YW, Input);

        if ( (network_listvw.listFlags & GuiList::GLIST_FLAG_IN_SELECT) || Input->KbdLastHit == Input::KC_UP || Input->KbdLastHit == Input::KC_DOWN )
        {
            netSel = network_listvw.selectedEntry;

            switch ( netSelMode )
            {
            case NETSCREEN_SERVERS:
                if ( netFinder && netSel >= 0 && netSel < (int)netFinder->Games().size() )
                    netSelServer = netFinder->Games()[netSel].Id;
                break;
            case NETSCREEN_CHOOSE_MAP:
                if ( netSel >= 0 && netSel < (int)mapDescriptions.size() )
                {
                    netLevelName = mapDescriptions[netSel].pstring;
                    netLevelIdentifier = p_YW->_globalMapRegions.MapRegions[ mapDescriptions[netSel].id ].Identifier;
                }
                break;

            default:
                break;
            }
        }

        network_listvw.Formate(p_YW);
    }

    if ( EnvMode == ENVMODE_NETPLAY )
    {
        if ( Input->KbdLastHit != Input::KC_NONE || Input->chr || Input->HotKeyID >= 0 )
        {
            if ( nInputMode )
                EditTypedText(Input, netName, netNameCurPos, netSelMode == NETSCREEN_SERVERS ? CallsignMaxSize : ChatMaxSize);

            if ( Input->KbdLastHit == Input::KC_RETURN )
            {
                switch ( netSelMode )
                {
                case NETSCREEN_SERVERS:
                    JoinSelectedServer();
                    break;
                case NETSCREEN_CHOOSE_MAP:
                    AfterMapChoose();
                    break;
                case NETSCREEN_INSESSION:
                    LobbySendChat();
                    break;
                default:
                    break;
                }
            }
            else if ( Input->KbdLastHit == Input::KC_ESCAPE )
            {
                if ( netSelMode == NETSCREEN_SERVERS )
                    ExitFromNetworkToMain();
                else
                    BackToServerList();
            }

            if ( Input->HotKeyID == 43 && !nInputMode && netSelMode == NETSCREEN_CHOOSE_MAP )
                p_YW->_helpURL = Locale::Text::Help(Locale::HELP_NETSELLVL);

            if ( netSel != -1 ){
                network_listvw.PosOnSelected(netSel);
            }

            Input->KbdLastHit = Input::KC_NONE;
        }
    }

    // Shown on the screens that have them: hidden first
    enableState.state = 0;

    static const int HiddenFirst[] = {1205, 1225, 1226, 1227, 1220, 1206, 1207, 1208, 1209, 1219, 1221,
                                      1210, 1211, 1212, 1213, 1214, 1215, 1216, 1217,
                                      UIWidgets::NETWORK_MENU_WIDGET_IDS::TXT_CALLSIGN,
                                      UIWidgets::NETWORK_MENU_WIDGET_IDS::BTN_CONNECT_IP,
                                      UIWidgets::NETWORK_MENU_WIDGET_IDS::BTN_REFRESH,
                                      UIWidgets::NETWORK_MENU_WIDGET_IDS::BTN_CREATE_SERVER};

    for ( int id : HiddenFirst )
    {
        enableState.butID = id;
        network_button->Disable(&enableState);
    }

    // The bottom row: on the list of games Join, Connect by IP, Refresh,
    // Create Server and Cancel, on the others Next, Cancel and Help
    placement.ypos = -1;

    if ( netSelMode == NETSCREEN_SERVERS )
    {
        static const int Row[] = {UIWidgets::NETWORK_MENU_WIDGET_IDS::BTN_NEXT,
                                  UIWidgets::NETWORK_MENU_WIDGET_IDS::BTN_CONNECT_IP,
                                  UIWidgets::NETWORK_MENU_WIDGET_IDS::BTN_REFRESH,
                                  UIWidgets::NETWORK_MENU_WIDGET_IDS::BTN_CREATE_SERVER,
                                  UIWidgets::NETWORK_MENU_WIDGET_IDS::BTN_CANCEL};

        int count = sizeof(Row) / sizeof(Row[0]);
        int width = (3 * button1LineWidth + 2 * buttonsSpace - (count - 1) * buttonsSpace) / count;

        for (int i = 0; i < count; i++)
        {
            placement.butID = Row[i];
            placement.xpos = i * (width + buttonsSpace);
            placement.width = width;
            network_button->setXYWidth(&placement);

            enableState.butID = Row[i];
            network_button->Enable(&enableState);
        }

        enableState.butID = UIWidgets::NETWORK_MENU_WIDGET_IDS::BTN_HELP;
        network_button->Disable(&enableState);

        network_button->SetText(UIWidgets::NETWORK_MENU_WIDGET_IDS::BTN_NEXT, Locale::Text::Netdlg(Locale::NETDLG_JOINGAME));

        // Nothing to join yet: shown, but not to be pressed
        if ( !netFinder || netFinder->Games().empty() )
        {
            enableState.state = 1;
            enableState.butID = UIWidgets::NETWORK_MENU_WIDGET_IDS::BTN_NEXT;
            network_button->Disable(&enableState);
            enableState.state = 0;
        }
    }
    else
    {
        const std::array<std::pair<int, int>, 3> row
        {{ {UIWidgets::NETWORK_MENU_WIDGET_IDS::BTN_NEXT, 0},
           {UIWidgets::NETWORK_MENU_WIDGET_IDS::BTN_CANCEL, bottomSecondBtnPosX},
           {UIWidgets::NETWORK_MENU_WIDGET_IDS::BTN_HELP, bottomThirdBtnPosX} }};

        for ( const auto &button : row )
        {
            placement.butID = button.first;
            placement.xpos = button.second;
            placement.width = button1LineWidth;
            network_button->setXYWidth(&placement);

            enableState.butID = button.first;
            network_button->Enable(&enableState);
        }

        network_button->SetText(UIWidgets::NETWORK_MENU_WIDGET_IDS::BTN_NEXT, Locale::Text::Common(Locale::CMN_OK));
    }

    // The line typed: the call sign right of its label above the list of
    // games, the message left of Send in the lobby
    enableState.butID = UIWidgets::NETWORK_MENU_WIDGET_IDS::TXTBOX;

    if ( !nInputMode )
    {
        network_button->Disable(&enableState);
    }
    else
    {
        network_button->Enable(&enableState);

        placement.butID = UIWidgets::NETWORK_MENU_WIDGET_IDS::TXTBOX;

        if ( netSelMode == NETSCREEN_SERVERS )
        {
            placement.ypos = 3 * (vertMenuSpace + p_YW->_fontH);

            std::string label = Locale::Text::Netdlg(Locale::NETDLG_CALLSIGN);
            int labelWidth = std::max(GFX::Engine.GetTileset(16)->GetWidth(label), GFX::Engine.GetTextWidth(label)) + p_YW->_fontH;

            NC_STACK_button::WidgetPlacement labelPlacement;
            labelPlacement.butID = UIWidgets::NETWORK_MENU_WIDGET_IDS::TXT_CALLSIGN;
            labelPlacement.xpos = 0;
            labelPlacement.ypos = placement.ypos;
            labelPlacement.width = labelWidth;
            network_button->setXYWidth(&labelPlacement);

            enableState.butID = UIWidgets::NETWORK_MENU_WIDGET_IDS::TXT_CALLSIGN;
            network_button->Enable(&enableState);

            placement.xpos = labelWidth;
            placement.width = netMenuWidth * 0.4;
        }
        else
        {
            placement.xpos = 0;
            placement.ypos = 14 * (vertMenuSpace + p_YW->_fontH);
            placement.width = netMenuWidth * 0.8;
        }

        network_button->setXYWidth(&placement);
        network_button->SetText(UIWidgets::NETWORK_MENU_WIDGET_IDS::TXTBOX, WithCursor(netName, netNameCurPos));
    }

    switch ( netSelMode )
    {
    case NETSCREEN_SERVERS:
        network_button->SetText(UIWidgets::NETWORK_MENU_WIDGET_IDS::TXT_MENU_TITLE, Locale::Text::Netdlg(Locale::NETDLG_GAMES));
        network_button->SetText(UIWidgets::NETWORK_MENU_WIDGET_IDS::TXT_MENU_DESCR_LINE1, Locale::Text::Netdlg(Locale::NETDLG_GAMESFOUND));
        network_button->SetText(UIWidgets::NETWORK_MENU_WIDGET_IDS::TXT_MENU_DESCR_LINE2, Locale::Text::Netdlg(Locale::NETDLG_GAMESCHOOSE));
        break;

    case NETSCREEN_CHOOSE_MAP:
        network_button->SetText(UIWidgets::NETWORK_MENU_WIDGET_IDS::TXT_MENU_TITLE, Locale::Text::Netdlg(Locale::NETDLG_SELLVL));

        network_button->SetText(UIWidgets::NETWORK_MENU_WIDGET_IDS::TXT_MENU_DESCR_LINE1, Locale::Text::Netdlg(Locale::NETDLG_TXT8));

        network_button->SetText(UIWidgets::NETWORK_MENU_WIDGET_IDS::TXT_MENU_DESCR_LINE2, Locale::Text::Netdlg(Locale::NETDLG_TXT9));
        break;

    case NETSCREEN_INSESSION:
    {
        enableState.butID = 1225;
        network_button->Enable(&enableState);

        network_button->SetText(1225, Locale::Text::Netdlg(Locale::NETDLG_SEND));

        enableState.butID = 1226;
        network_button->Enable(&enableState);

        enableState.butID = 1227;
        network_button->Enable(&enableState);

        if ( !netLevelName.empty() )
            network_button->SetText(1226, netLevelName);
        else
            network_button->SetText(1226, " ");

        enableState.butID = 1220;
        network_button->Enable(&enableState);

        // What everyone plays: one of the level's races with an icon, the
        // last button for watching or the level's other factions. Several
        // may play the same.
        const Net::Lobby *lobby = (netClient && netClient->HasLobby()) ? &netClient->GetLobby() : NULL;
        const Net::Lobby::Member *me = lobby ? lobby->Find(netClient->MyId()) : NULL;
        uint8_t mine = me ? me->Faction : 0;
        uint8_t factions = lobby ? lobby->Factions : 0;

        const std::array<std::pair<int, uint8_t>, 4> raceButtons
        {{ {1206, World::OWNER_RESIST}, {1207, World::OWNER_GHOR}, {1208, World::OWNER_MYKO}, {1209, World::OWNER_TAER} }};

        for ( const auto &race : raceButtons )
        {
            enableState.butID = race.first;

            if ( factions & (1 << race.second) )
                network_button->Enable(&enableState);
            else
                network_button->Disable(&enableState);

            btnState.butID = race.first;
            btnState.state = (mine == race.second) ? 1 : 0;
            network_button->SetState(&btnState);
        }

        enableState.butID = 1205;
        network_button->Enable(&enableState);
        network_button->SetText(1205, LobbyOtherChoiceText());

        // The host starts once everyone else is ready
        bool allReady = true;

        if ( lobby )
        {
            for ( const Net::Lobby::Member &m : lobby->Members )
            {
                if ( !m.Ready && !m.Leader )
                    allReady = false;
            }
        }

        if ( isHost )
        {
            network_button->SetText(UIWidgets::NETWORK_MENU_WIDGET_IDS::TXT_MENU_TITLE, Locale::Text::Netdlg(Locale::NETDLG_STARTOR));

            network_button->SetText(UIWidgets::NETWORK_MENU_WIDGET_IDS::TXT_MENU_DESCR_LINE1, Locale::Text::Netdlg(Locale::NETDLG_LOBBYCHOOSE));

            network_button->SetText(UIWidgets::NETWORK_MENU_WIDGET_IDS::TXT_MENU_DESCR_LINE2, Locale::Text::Netdlg(Locale::NETDLG_LOBBYHOSTS));

            network_button->SetText(1201, Locale::Text::Netdlg(Locale::NETDLG_START));

            if ( !allReady || !lobby )
            {
                enableState.state = 0;
                enableState.butID = 1201;
                network_button->Disable(&enableState);
            }
        }
        else
        {
            network_button->SetText(UIWidgets::NETWORK_MENU_WIDGET_IDS::TXT_MENU_TITLE, Locale::Text::Netdlg(Locale::NETDLG_WAITOR));

            network_button->SetText(UIWidgets::NETWORK_MENU_WIDGET_IDS::TXT_MENU_DESCR_LINE1, Locale::Text::Netdlg(Locale::NETDLG_LOBBYCHOOSE));

            network_button->SetText(UIWidgets::NETWORK_MENU_WIDGET_IDS::TXT_MENU_DESCR_LINE2, Locale::Text::Netdlg(Locale::NETDLG_LOBBYWAITS));

            if ( lobby )
            {
                enableState.butID = 1219;
                network_button->Enable(&enableState);

                enableState.butID = 1221;
                network_button->Enable(&enableState);
            }

            enableState.butID = 1201;
            network_button->Disable(&enableState);
        }

        // Who is there: four rows, the last one counting those it can't
        // show
        static const int NameRows[4] = {1210, 1211, 1212, 1213};
        static const int StatusRows[4] = {1214, 1215, 1216, 1217};
        size_t count = lobby ? lobby->Members.size() : 0;

        for (size_t i = 0; i < 4; i++)
        {
            enableState.butID = NameRows[i];
            network_button->Enable(&enableState);

            enableState.butID = StatusRows[i];
            network_button->Enable(&enableState);

            std::string name = " ";
            std::string statusIcons("     "); // 5 spaces

            if ( i == 3 && count > 4 )
            {
                name = fmt::sprintf(Locale::Text::Netdlg(Locale::NETDLG_MOREPLAYERS), (int)(count - 3));
            }
            else if ( i < count )
            {
                const Net::Lobby::Member &m = lobby->Members[i];

                name = m.Name;

                if ( m.Leader )
                    name = fmt::sprintf(Locale::Text::Netdlg(Locale::NETDLG_ISHOST), name);

                switch ( m.Faction )
                {
                case World::OWNER_RESIST:
                    statusIcons[0] = 'P';
                    break;
                case World::OWNER_GHOR:
                    statusIcons[0] = 'R';
                    break;
                case World::OWNER_MYKO:
                    statusIcons[0] = 'T';
                    break;
                case World::OWNER_TAER:
                    statusIcons[0] = 'V';
                    break;
                case 0:
                    name = fmt::sprintf(Locale::Text::Netdlg(Locale::NETDLG_ISWATCHING), name);
                    break;
                default:
                    name += " - " + LobbyFactionName(m.Faction);
                    break;
                }

                if ( m.Ready || m.Leader )
                    statusIcons[2] = 'h';
            }

            network_button->SetText(NameRows[i], name);
            network_button->SetText(StatusRows[i], statusIcons);
        }
    }
    break;

    default:
        break;
    }

}

bool UserData::LoadSample(int sampleID, const std::string &file)
{
    std::string rsrc = Common::Env.SetPrefix("rsrc", "data:");

    NC_STACK_wav *wav = Nucleus::CInit<NC_STACK_wav>({{NC_STACK_rsrc::RSRC_ATT_NAME, std::string(file)}});
    if ( !wav )
        return false;

    samples1[sampleID] = wav;
    samples1_info.Sounds[sampleID].PSample = wav->GetSampleData();

    if (sampleID == World::SOUND_ID_VOLUME ||
        sampleID == World::SOUND_ID_SLIDER ||
        sampleID == World::SOUND_ID_TEXTAPPEAR ||
        sampleID == World::SOUND_ID_TIMERCOUNT)
        samples1_info.Sounds[sampleID].SetLoop(true);

    Common::Env.SetPrefix("rsrc", rsrc);
    return true;
}

bool UserData::SaveBuildProtoState()
{
    return p_YW->SaveSettings(this, "settings.tmp", (World::SDF_BUDDY | World::SDF_PROTO | World::SDF_USER));
}

void UserData::SaveSettings()
{
    p_YW->SaveSettings(this, fmt::sprintf("%s/user.txt", UserName), World::SDF_ALL);
    SaveProfileName();
}

// The profile as the one the game was last played with, which it starts
// with next
void UserData::SaveProfileName()
{
    FSMgr::FileHandle fil = uaOpenFile("env:user.def", "w");
    if ( fil.OK() )
        fil.write(UserName.c_str(), UserName.size());
}

bool UserData::ShellSoundsLoad()
{
    ScriptParser::HandlersList hndls {
        new World::Parsers::ShellSoundParser(this),
        new World::Parsers::ShellTracksParser(this),
    };

    return ScriptParser::ParseFile("env:world.ini", hndls, 0) || ScriptParser::ParseFile("data:world.ini", hndls, 0);
}

int UserData::InputIndexFromConfig(uint32_t type, uint32_t index)
{
    static const std::array<int, 5> BUTTON
    {
        World::INPUT_BIND_FIRE,       World::INPUT_BIND_CAMFIRE,
        World::INPUT_BIND_GUN,        World::INPUT_BIND_BRAKE,
        World::INPUT_BIND_WAPOINT
    };

    static const std::array<int, 6> SLIDER
    {
        World::INPUT_BIND_FLY_DIR,    World::INPUT_BIND_FLY_HEIGHT,
        World::INPUT_BIND_FLY_SPEED,  World::INPUT_BIND_DRIVE_DIR,
        World::INPUT_BIND_DRIVE_SPEED,World::INPUT_BIND_GUN_HEIGHT,
    };

    static const std::array<int, 48> HOTKEY
    {
        World::INPUT_BIND_ORDER,      World::INPUT_BIND_ATTACK,
        World::INPUT_BIND_NEW,        World::INPUT_BIND_ADD,
        World::INPUT_BIND_CONTROL,    -1,
        -1,                           World::INPUT_BIND_AUTOPILOT,
        World::INPUT_BIND_MAP,        World::INPUT_BIND_SQ_MANAGE,

        // 10
        World::INPUT_BIND_LANDLAYER,  World::INPUT_BIND_OWNER,
        World::INPUT_BIND_HEIGHT,     -1,
        World::INPUT_BIND_LOCKVIEW,   -1,
        World::INPUT_BIND_ZOOMIN,     World::INPUT_BIND_ZOOMOUT,
        World::INPUT_BIND_MINIMAP,    -1,

        // 20
        World::INPUT_BIND_NEXT_COMM,  World::INPUT_BIND_TO_HOST,
        World::INPUT_BIND_NEXT_UNIT,  World::INPUT_BIND_TO_COMM,
        World::INPUT_BIND_QUIT,       World::INPUT_BIND_HUD,
        -1,                           World::INPUT_BIND_LOG_WND,
        -1,                           -1,

        // 30
        -1,                           World::INPUT_BIND_LAST_MSG,
        World::INPUT_BIND_PAUSE,      -1,
        -1,                           -1,
        -1,                           World::INPUT_BIND_TO_ALL,
        World::INPUT_BIND_AGGR_1,     World::INPUT_BIND_AGGR_2,

        // 40
        World::INPUT_BIND_AGGR_3,     World::INPUT_BIND_AGGR_4,
        World::INPUT_BIND_AGGR_5,     World::INPUT_BIND_HELP,
        World::INPUT_BIND_LAST_SEAT,  World::INPUT_BIND_SET_COMM,
        World::INPUT_BIND_ANALYZER,   World::INPUT_BIND_REWIND
    };

    if ( type == World::INPUT_BIND_TYPE_BUTTON && index < BUTTON.size())
        return BUTTON[index];
    else if ( type == World::INPUT_BIND_TYPE_SLIDER && index < SLIDER.size() )
        return SLIDER[index];
    else if ( type == World::INPUT_BIND_TYPE_HOTKEY && index < HOTKEY.size() )
        return HOTKEY[index];
    return -1;
}

std::string UserData::SaveGamePath(const std::string &username)
{
    return fmt::sprintf("save:%s/0.sav", username);
}

bool UserData::HasSaveGame(const std::string &username)
{
    return uaFileExist( SaveGamePath(username) );
}

std::string UserData::SessionPath(const std::string &username)
{
    return fmt::sprintf("save:%s/play.rec", username);
}

// The saved game and the level left unfinished are looked for again: the
// shell opened anew, or the profile changed
void UserData::LookForSavedGamesAgain()
{
    sgmSaveExist = 0;
    continueLevel = -1;
}

// The campaign's level whose recording ends unfinished, as when the game was
// quit while it was played, and which can still be played: 0 when there's
// none. Looked for once, until LookForSavedGamesAgain.
int UserData::UnfinishedLevel()
{
    if ( continueLevel >= 0 )
        return continueLevel;

    continueLevel = 0;

    std::string path = SessionPath(UserName);
    World::Recording recording;

    if ( !uaFileExist(path) || !recording.Open(path) || recording.End() != World::END_UNFINISHED )
        return 0;

    const auto &regions = p_YW->_globalMapRegions.MapRegions;
    int level = p_YW->FindLevel(recording.GetLevel().Identifier);

    if ( level > 0 && level < (int)regions.size() &&
         (regions[level].Status == TMapRegionInfo::STATUS_ENABLED || regions[level].Status == TMapRegionInfo::STATUS_COMPLETED) )
        continueLevel = level;

    return continueLevel;
}

// Goes on with the level left unfinished, from its recording's last
// keyframe
void UserData::ContinueGame()
{
    sub_bar_button->HideScreen();
    envAction.action = EnvAction::ACTION_CONTINUE;
}

