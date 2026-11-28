#ifndef WORLD_PREDICTION_H_INCLUDED
#define WORLD_PREDICTION_H_INCLUDED

#include <cstdint>
#include <deque>

#include "../vectors.h"
#include "frame.h"
#include "playercontrols.h"
#include "state.h"
#include "viewstream.h"

class NC_STACK_ypaworld;
class NC_STACK_ypabact;

namespace World
{

// Driving a unit at this machine in a game that runs elsewhere (client-side
// prediction). The game goes by the player's controls a while after they
// make them, and what it makes of them comes back later still. So the unit
// the player drives (Player::Driven) is stepped here as well, as the game
// steps it, by their controls as they make them: it moves as soon as they
// steer. As the game sends the unit as it had it after a step
// (ControlledUnit), with the number of the controls it went by, the unit
// here starts over from there and goes by the controls the game hadn't gone
// by yet again.
//
// Only that unit is driven here, and only as far as the controls decide:
// where it goes, where the player sees from and aims its gun, and its
// weapons' reload and look as it fires. It's the only unit in this world,
// which decides nothing (NC_STACK_ypaworld::_decides): it runs into no other
// units, deals and takes no damage, says nothing, and what it fires is gone
// as soon as it's fired. Everything else is drawn as the game sends it, its
// shots included: they show a round trip after the player fires them, from
// where the game had the unit then.
class Prediction
{
public:
    // In the world of a game watched live, whose units' state has the
    // fields of unitSchema in the game's build (State::MakeUnitSchema)
    Prediction(NC_STACK_ypaworld *world, const State::Schema &unitSchema);
    ~Prediction();

    // Whether this build reads the game's units: the same fields
    bool Possible() const { return _possible; }

    // The unit as the game had it after a step: driven on from there by the
    // controls since
    void FromGame(const ControlledUnit &unit);

    // The player's controls of a step, as they're sent to the game: the
    // unit goes by them, while the frame drawn last has the player driving
    // it
    void Steer(const PlayerControls &controls, const Frame &drawn, uint32_t player);

    // The unit driven, 0 for none: none when the game hasn't sent it for a
    // while, nor once a frame drawn has the player no longer driving it, as
    // when it's destroyed or they look from a missile, until the game sends
    // it again
    uint32_t UnitId() const;

    // A frame drawn as the player drives the unit: the unit where it is
    // fraction of the way from the step before the last to the last, the
    // player's camera on it, and its gun, weapons and sounds as the last
    // left them. Returns the unit, 0 when it isn't driven in the frame.
    uint32_t Apply(Frame &frame, uint32_t player, float fraction);

protected:
    // Controls made, and where the unit was after going by them here, if
    // it was driven then
    struct Steered
    {
        PlayerControls Controls;
        bool Driven = false;
        vec3d Position;
    };

    void StepUnit(const PlayerControls &controls);
    void MakeFrame(Frame &out) const;
    void Drop();

    NC_STACK_ypaworld *_world;
    bool _possible = false;
    FrameMaker _maker;             // Of this build's view

    NC_STACK_ypabact *_unit = NULL;
    uint8_t _kind = 0;
    uint32_t _id = 0;
    int32_t _time = 0;             // The game's time of the unit's state
    uint32_t _sinceGame = 0;       // Steps since the game sent it
    bool _overInGame = false;      // A frame drawn had the player no longer drive it
    std::deque<Steered> _steered;  // The last controls made, the oldest first

    // The unit, and the camera on it, as frames have them after the step
    // before the last and after the last
    Frame _before, _now;
    vec3d _correction;             // From where it's driven to where it's drawn

    // How far the game had the unit from where it was here after the same
    // controls: how well it was predicted
    uint32_t _corrections = 0;
    double _errorSum = 0.0, _errorMax = 0.0;
};

}

#endif
