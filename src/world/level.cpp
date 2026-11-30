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

std::string LevelValue(const std::string &description, const std::string &key)
{
    size_t pos = 0;

    while ( pos < description.size() )
    {
        size_t end = description.find('\n', pos);
        std::string line = description.substr(pos, end == std::string::npos ? std::string::npos : end - pos);
        pos = end == std::string::npos ? description.size() : end + 1;

        line.erase(std::min(line.find_first_of(";\r"), line.size()));

        size_t start = line.find_first_not_of(" \t");
        size_t equals = line.find('=');

        if ( start == std::string::npos || equals == std::string::npos || equals <= start )
            continue;

        std::string name = line.substr(start, equals - start);
        name.erase(name.find_last_not_of(" \t") + 1);

        if ( !StriCmp(name, key) )
        {
            std::string value = line.substr(equals + 1);
            value.erase(0, value.find_first_not_of(" \t"));
            value.erase(value.find_last_not_of(" \t") + 1);
            return value;
        }
    }

    return std::string();
}

std::string LevelTitle(const std::string &description)
{
    return LevelValue(description, "title_default");
}

bool LevelSaysNetworkRules(const std::string &description)
{
    return StrGetBool(LevelValue(description, "network_rules"));
}

std::string WithNetworkRules(const std::string &description)
{
    if ( LevelSaysNetworkRules(description) )
        return description;

    // After the line that begins begin_level, its line ends as the file's
    size_t pos = 0;

    while ( pos < description.size() )
    {
        size_t end = description.find('\n', pos);
        size_t next = end == std::string::npos ? description.size() : end + 1;
        std::string line = description.substr(pos, next - pos);

        line.erase(std::min(line.find_first_of(";\r\n"), line.size()));

        size_t start = line.find_first_not_of(" \t");

        if ( start != std::string::npos && !StriCmp(line.substr(start, line.find_last_not_of(" \t") + 1 - start), "begin_level") )
        {
            bool crlf = end != std::string::npos && end > 0 && description[end - 1] == '\r';
            std::string added = std::string("    network_rules = yes") + (crlf ? "\r\n" : "\n");

            if ( end == std::string::npos )
                added = (crlf ? "\r\n" : "\n") + added;

            return description.substr(0, next) + added + description.substr(next);
        }

        pos = next;
    }

    return description;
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
