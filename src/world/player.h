#ifndef WORLD_PLAYER_H_INCLUDED
#define WORLD_PLAYER_H_INCLUDED

#include <cstdint>
#include <deque>
#include <string>
#include "../ypabact.h"
#include "playerorder.h"

namespace World
{

// Whether a unit in this status (BACT_STATUS_*) goes on as its driver steers it
inline bool Drivable(uint8_t status)
{
    return status == BACT_STATUS_NORMAL || status == BACT_STATUS_IDLE;
}

// Someone playing a faction. The world has the player at this machine (its
// local player), whose view is what the screen shows.
//
// Any number of players can play a faction together; one no one plays is
// played by its AI.
//
// A player looks from one unit, which any number of players can look from,
// and controls one, which only one player can control at a time. Usually
// they're the same unit; the camera can ride a missile while the unit that
// fired it is still controlled.
//
// The players who play a faction are in the state's view, and so in saves
// and recordings: replays can follow any of them.
//
// A player drives the unit they control while they look from it and it goes
// on as they steer it (Drivable). A player at another machine than the
// game's drives it there as well, ahead of the game, from where the game has
// it after each step (World::Prediction).
struct Player
{
    uint32_t Id = 0;                      // Unique in the level, from 1
    std::string Name;                     // At most NameLength characters
    uint8_t Owner = 0;                    // The faction played, 0 for none
    NC_STACK_ypabact *HostStation = NULL; // Where their orders go
    NC_STACK_ypabact *Unit = NULL;        // Looked from: the camera and the HUD
    NC_STACK_ypabact *Controls = NULL;    // Moved by their controls
    TInputState *Input = NULL;            // Their controls this step
    TUserOrder Order;                     // To their host station, this step
    uint32_t Aim = 0;                     // The unit the sights of the one they
                                          // control lock on to this step, by id

    // Orders from another machine, carried out as steps go
    // (NC_STACK_ypaworld::ApplyPlayerOrder): those to a host station or a
    // squad one a step, the rest along with them. No more than MaxPending
    // wait, far more than a player's interface makes in a step.
    std::deque<PlayerOrder> Pending;
    static constexpr size_t MaxPending = 1024;

    // The unit they drive, NULL for none
    NC_STACK_ypabact *Driven() const;

    // Where they see from, as the unit they look from places the camera
    vec3d CameraPosition;
    mat3x3 CameraRotation;

    // For a player at another machine, what the world keeps of its local
    // player's: the owner of the sector their unit was in before the step,
    // and when they were last told they entered an enemy's sector. Not in
    // the state: after a restore they start over.
    uint8_t OldSectorOwner = 0;
    uint32_t EnemySectorTime = 0;

    // A player at another machine who got in a unit after theirs was
    // destroyed takes no damage in it until this game time, as the local
    // player for a while (NC_STACK_ypaworld::_invulnerable). Not in the
    // state either.
    int32_t ProtectedUntil = 0;

    static constexpr size_t NameLength = 24;
};

inline NC_STACK_ypabact *Player::Driven() const
{
    return Controls && Controls == Unit && Drivable(Controls->_status) ? Controls : NULL;
}

}

#endif
