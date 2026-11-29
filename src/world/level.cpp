#include <algorithm>
#include <cstdio>

#include "level.h"
#include "../utils.h"

namespace World
{

// The letters of ISO 8859-1 from 0xC0 on as plain ones, Germany's umlauts as
// it writes them without; empty for the two that aren't letters
static const char *const AccentedLetters[64] =
{
    "a", "a", "a", "a", "ae", "a", "ae", "c", "e", "e", "e", "e", "i", "i", "i", "i",
    "d", "n", "o", "o", "o", "o", "oe", "", "o", "u", "u", "u", "ue", "y", "th", "ss",
    "a", "a", "a", "a", "ae", "a", "ae", "c", "e", "e", "e", "e", "i", "i", "i", "i",
    "d", "n", "o", "o", "o", "o", "oe", "", "o", "u", "u", "u", "ue", "y", "th", "y",
};

std::string IdentifierWords(const std::string &text)
{
    std::string out;
    bool apart = false; // A word ended: an underscore comes before the next

    for ( unsigned char c : text )
    {
        char one[2] = {0, 0};
        const char *letters = NULL;

        if ( c >= 'A' && c <= 'Z' )
            one[0] = c - 'A' + 'a';
        else if ( (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') )
            one[0] = c;
        else if ( c == '\'' )
            continue;
        else if ( c >= 0xC0 )
            letters = AccentedLetters[c - 0xC0];

        if ( one[0] )
            letters = one;

        if ( !letters || !*letters )
        {
            apart = true;
            continue;
        }

        if ( apart && !out.empty() )
            out += '_';

        apart = false;
        out += letters;
    }

    return out;
}

bool IsLevelIdentifier(const std::string &text)
{
    if ( text.empty() || text.size() > LevelIdentifierMax || text.front() == '_' || text.back() == '_' )
        return false;

    for (size_t i = 0; i < text.size(); i++)
    {
        char c = text[i];

        if ( c == '_' )
        {
            if ( text[i - 1] == '_' )
                return false;
        }
        else if ( !(c >= 'a' && c <= 'z') && !(c >= '0' && c <= '9') )
        {
            return false;
        }
    }

    // No file can have these names on Windows, whatever its extension
    for ( const char *device : {"con", "prn", "aux", "nul"} )
    {
        if ( text == device )
            return false;
    }

    if ( text.size() == 4 && (text.compare(0, 3, "com") == 0 || text.compare(0, 3, "lpt") == 0) &&
         text[3] >= '0' && text[3] <= '9' )
        return false;

    return true;
}

bool IsLevelIdentifierOrNone(const std::string &text)
{
    return text.empty() || IsLevelIdentifier(text);
}

std::string LevelTitle(const std::string &description)
{
    size_t pos = 0;

    while ( pos < description.size() )
    {
        size_t end = description.find('\n', pos);
        std::string line = description.substr(pos, end == std::string::npos ? std::string::npos : end - pos);
        pos = end == std::string::npos ? description.size() : end + 1;

        line.erase(std::min(line.find_first_of(";\r"), line.size()));

        size_t key = line.find_first_not_of(" \t");
        size_t equals = line.find('=');

        if ( key == std::string::npos || equals == std::string::npos || equals <= key )
            continue;

        std::string name = line.substr(key, equals - key);
        name.erase(name.find_last_not_of(" \t") + 1);

        if ( !StriCmp(name, "title_default") )
        {
            std::string title = line.substr(equals + 1);
            title.erase(0, title.find_first_not_of(" \t"));
            title.erase(title.find_last_not_of(" \t") + 1);
            return title;
        }
    }

    return std::string();
}

std::string MakeLevelIdentifier(const std::string &campaign, int number, const std::string &title)
{
    char digits[16];
    snprintf(digits, sizeof(digits), "%03d", number);

    std::string identifier = IdentifierWords(campaign);

    if ( !identifier.empty() )
        identifier += '_';

    identifier += digits;

    std::string words = IdentifierWords(title);

    if ( !words.empty() )
        identifier += "_" + words;

    if ( identifier.size() > LevelIdentifierMax )
    {
        identifier.resize(LevelIdentifierMax);

        while ( identifier.back() == '_' )
            identifier.pop_back();
    }

    return identifier;
}

}
