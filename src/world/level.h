#ifndef WORLD_LEVEL_H_INCLUDED
#define WORLD_LEVEL_H_INCLUDED

#include <cstddef>
#include <string>

namespace World
{

// A level as it's set up: what its recording keeps and a network game's
// server sends its clients, so that it needs no file of the machine it's set
// up at. The game's data it names (its set, sky and the scripts it
// includes) come from the machine's game.
struct Level
{
    // Its name, which files of it can be named by (IsLevelIdentifier);
    // empty for a level without one, as a generated level may be, which
    // whoever keeps it names
    std::string Identifier;

    // Made for network games and played by their rules, as the levels of
    // levels:multi are
    bool Network = false;

    // The text of its .ldf, read by the script parsers
    std::string Description;
};

// The most bytes an identifier has
constexpr size_t LevelIdentifierMax = 64;

// Whether the text can name a level: words of lowercase letters a-z and
// digits joined by single underscores, at most LevelIdentifierMax bytes,
// and none of the names Windows keeps for its devices (con, nul, com1 ...),
// so that it names a file on any system
bool IsLevelIdentifier(const std::string &text);

// Whether a level can go by the text: an identifier, or none (empty)
bool IsLevelIdentifierOrNone(const std::string &text);

// The identifier of one of the game's own levels: its campaign (net for a
// network level), its number in three digits and its title, as
// main_021_drak; the title cut to fit
std::string MakeLevelIdentifier(const std::string &campaign, int number, const std::string &title);

// The words of a text (ISO 8859-1) as an identifier has them: lowercase,
// accented letters as plain ones, apostrophes left out and an underscore
// between words
std::string IdentifierWords(const std::string &text);

// A level's title_default, all of it (the script parsers give only its first
// word); empty when its description has none
std::string LevelTitle(const std::string &description);

}

#endif
