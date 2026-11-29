#ifndef WORLD_FRAMESOUNDS_H_INCLUDED
#define WORLD_FRAMESOUNDS_H_INCLUDED

#include <array>
#include <cstdint>
#include <unordered_map>

#include "../system/sound.h"
#include "../ypabact.h"
#include "frame.h"

class NC_STACK_ypaworld;

namespace World
{

class FrameSource;

// What's heard of a game drawn from frames, as a replay or a game played
// elsewhere is: as the game had it where it was played. Its view has what
// the game decided of each unit's sounds (TSndCarrier): which it has on, how
// many times it started each, and its engine's volume. Every unit drawn has
// a carrier of its own here, set up from its prototype as the game sets up a
// unit's, whose sounds start and stop as the game started and stopped them,
// step by step, and which is where the unit is drawn, its engine's pitch as
// its class has it at the speed it's drawn going. They play through the
// game's sound engine, heard from where the frame is seen, with the voices
// of the messages the game showed, the interface's own sounds while it's
// played, and the music.
class FrameSounds
{
public:
    explicit FrameSounds(NC_STACK_ypaworld *world);
    ~FrameSounds();

    // How a frame is drawn, for what's heard of it
    struct Drawn
    {
        bool Jumped = false;    // Not on from the frame drawn before (FrameSource::Jumped)
        bool Paused = false;    // Nothing goes on: only the music is heard
        double Rate = 1.0;      // Steps it plays on by in a step of real time
        int32_t RealTicks = 0;  // Since the frame drawn before, in 1/1024 s
        vec3d Position;         // Where it's seen from
        mat3x3 Rotation;
        bool Cut = false;       // The camera was put elsewhere, not moved there
        uint32_t Viewer = 0;    // The unit looked from, heard as the game has a player's
        uint32_t Driven = 0;    // The unit the player drives here ahead of the game
                                // (World::Prediction): heard as the frame drawn has it
        int Voices = -1;        // The faction whose messages' voices are
                                // heard (StepMessage::For); -1 for none
        bool Interface = false; // The game's interface is played: its own sounds
    };

    // Heard as a frame is drawn, with what the steps passed since the frame
    // before started and stopped, as the source has them. Returns how the
    // sound shakes the camera.
    mat3x3 Play(const Frame &frame, const FrameSource &source, const Drawn &drawn);

    // Nothing more is heard of the units, nor of the voice
    void Stop();

protected:
    // A unit drawn, and what's been heard of it
    struct Unit
    {
        TSndCarrier Carrier;
        uint8_t Type = 0, Vehicle = 0;  // What its carrier was set up from
        NC_STACK_ypabact::EngineSpecs Engine; // And its engine's pitch
        int EnginePitch = 0;            // As it went at the step last taken
        vec3f StepPosition;             // Where it was then
        uint32_t Step = 0;
        bool Stepped = false;
        uint16_t On = 0;                // The sounds it had on at the step last taken
        std::array<uint8_t, TSndCarrier::DecidedSounds> Seen = {};  // Its starts then
        std::array<uint8_t, TSndCarrier::DecidedSounds> Heard = {}; // Those heard
        uint32_t HeardUntil = 0;        // Until this step, only starts beyond those
                                        // heard are heard
        vec3d Position;                 // Where it was heard from last
        bool Placed = false;
        bool Viewed = false;
    };

    Unit &Track(const Frame::Unit &u);
    void Untrack(uint32_t id);

    // A step: what its units started and stopped, and its messages
    void Take(const Frame &frame, bool oneShots, const Drawn &drawn);
    void TakeUnit(Unit &unit, const Frame::Unit *u, const Frame::UnitInfo &info, uint32_t step, bool oneShots);

    // Where a unit was at a step taken, and its engine's pitch as it went
    // there since the step taken before
    void TakeMove(Unit &unit, const Frame::Unit &u, uint32_t step);

    // Not on from the step before: only the looping sounds on now play
    void Resync(const Frame &frame);

    void Say(const Frame &frame, const StepMessage &msg);

    NC_STACK_ypaworld *_world;
    std::unordered_map<uint32_t, Unit> _units;

    bool _started = false;
    uint32_t _step = 0;         // The last step taken
    vec3d _listener;            // Where it was heard from
    bool _listenerPlaced = false;
    uint32_t _viewer = 0;

    uint32_t _voiceUnit = 0;    // Saying the message
    bool _voiceOwn = false;     // The player's own host station says it
};

}

#endif
