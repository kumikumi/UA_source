#include <algorithm>

#include "framesounds.h"
#include "playback.h"
#include "consts.h"
#include "../yw.h"
#include "../ypatank.h"
#include "../ypaflyer.h"
#include "../ypaufo.h"
#include "../yparobo.h"

namespace World
{

// Steps taken one by one between two frames drawn: further on than that, it
// starts over from the frame drawn, as after a jump
static const uint32_t MaxStepsTaken = CVStepsPerSecond;

// What plays once is started from steps this close to the one drawn, while
// it plays this fast or slower: more would come all at once
static const uint32_t MaxStartLag = 8;
static const double MaxStartRate = 2.0;

// After a unit's starts counted back, as when the unit the player drove here
// ahead of the game is drawn as the game had it again, the starts heard
// stay heard this many steps: the game had them later
static const uint32_t HeardSteps = 2 * CVStepsPerSecond;

// The unit a player looks from is heard from this far off, as the game has
// its own (NC_STACK_ypabact::Update)
static const double ViewerSoundOffset = 400.0;

// Moved that far in that many ticks, as fast as the game has units go: a
// unit goes speed * 6 a second, the second taken as 1000 ticks
static vec3d Velocity(const vec3d &moved, int32_t ticks)
{
    return moved * (1000.0 / (6.0 * ticks));
}

// The pitch of a unit's engine going that fast, as the Move of its class
// sets it. Guns and missiles leave it as their prototype has it.
static int EnginePitch(uint8_t type, const NC_STACK_ypabact::EngineSpecs &engine, const TSampleData *sample, float speed)
{
    switch ( type )
    {
    case BACT_TYPES_BACT:
        return NC_STACK_ypabact::EnginePitch(engine, sample, speed);

    case BACT_TYPES_TANK:
    case BACT_TYPES_CAR:
        return NC_STACK_ypatank::EnginePitch(engine, sample, speed);

    case BACT_TYPES_FLYER:
        return NC_STACK_ypaflyer::EnginePitch(engine, sample, speed);

    case BACT_TYPES_UFO:
        return NC_STACK_ypaufo::EnginePitch(engine, sample, speed);

    case BACT_TYPES_ROBO:
        return NC_STACK_yparobo::EnginePitch(engine, sample, speed);

    default:
        return engine.Pitch;
    }
}

FrameSounds::FrameSounds(NC_STACK_ypaworld *world)
: _world(world)
{
}

FrameSounds::~FrameSounds()
{
    Stop();
}

void FrameSounds::Stop()
{
    for ( auto &it : _units )
        SFXEngine::SFXe.StopCarrier(&it.second.Carrier);

    _units.clear();
    _world->_voiceMessage.Reset();

    _started = false;
    _listenerPlaced = false;
}

FrameSounds::Unit &FrameSounds::Track(const Frame::Unit &u)
{
    auto it = _units.find(u.Id);

    if ( it != _units.end() && it->second.Type == u.Type && it->second.Vehicle == u.Vehicle )
        return it->second;

    if ( it != _units.end() )
        Untrack(u.Id);

    // Its sounds as the game gives a unit of its prototype, and what its
    // engine's pitch goes by, as CreateVehicle and SetVehicleAssets give it
    Unit &unit = _units[u.Id];
    unit.Type = u.Type;
    unit.Vehicle = u.Vehicle;

    if ( u.Type == BACT_TYPES_MISSLE )
    {
        if ( u.Vehicle < _world->_weaponProtos.size() )
            NC_STACK_ypaworld::SetWeaponSounds(unit.Carrier, _world->_weaponProtos[u.Vehicle]);
    }
    else if ( u.Vehicle < _world->_vhclProtos.size() )
    {
        World::TVhclProto &vhcl = _world->_vhclProtos[u.Vehicle];
        NC_STACK_ypaworld::SetVehicleSounds(unit.Carrier, vhcl);

        unit.Engine.PitchMax = vhcl.max_pitch;
        unit.Engine.Force = vhcl.force;
        unit.Engine.Mass = vhcl.mass;
        unit.Engine.AirConst = vhcl.airconst;
    }

    if ( !unit.Carrier.Sounds.empty() )
        unit.Engine.Pitch = unit.Carrier.Sounds[0].Pitch;

    unit.EnginePitch = unit.Engine.Pitch;
    return unit;
}

void FrameSounds::Untrack(uint32_t id)
{
    auto it = _units.find(id);

    if ( it == _units.end() )
        return;

    SFXEngine::SFXe.StopCarrier(&it->second.Carrier);
    _units.erase(it);
}

void FrameSounds::TakeMove(Unit &unit, const Frame::Unit &u, uint32_t step)
{
    // How fast it went, by the game's step time; further than units go is
    // no move but a jump
    float speed = 0.0;

    if ( unit.Stepped && step > unit.Step )
    {
        uint32_t steps = step - unit.Step;
        float moved = (u.Position - unit.StepPosition).length();

        if ( moved <= Frame::MaxStepMove * steps )
            speed = moved / (steps * CVStepTicks / 1000.0 * 6.0);
    }

    if ( !unit.Carrier.Sounds.empty() )
        unit.EnginePitch = EnginePitch(unit.Type, unit.Engine, unit.Carrier.Sounds[0].PSample, speed);

    unit.StepPosition = u.Position;
    unit.Step = step;
    unit.Stepped = true;
}

void FrameSounds::TakeUnit(Unit &unit, const Frame::Unit *u, const Frame::UnitInfo &info, uint32_t step, bool oneShots)
{
    if ( u )
        TakeMove(unit, *u, step);

    TSndCarrier &carrier = unit.Carrier;
    size_t count = std::min(carrier.Sounds.size(), (size_t)TSndCarrier::DecidedSounds);

    for (size_t slot = 0; slot < count; slot++)
    {
        uint8_t starts = info.SoundStarts[slot];
        uint16_t bit = 1 << slot;
        bool loop = carrier.Sounds[slot].IsLoop();

        if ( (uint8_t)(starts - unit.Seen[slot]) >= 128 )
            unit.HeardUntil = step + HeardSteps;

        unit.Seen[slot] = starts;

        // Started again since it was last heard to
        bool started = false;

        if ( (uint8_t)(starts - unit.Heard[slot] - 1) < 127 )
        {
            unit.Heard[slot] = starts;

            if ( loop || oneShots )
            {
                SFXEngine::SFXe.startSound(&carrier, slot);
                started = true;
            }
        }
        else if ( step >= unit.HeardUntil )
        {
            unit.Heard[slot] = starts;
        }

        bool on = (info.SoundsOn & bit) != 0;

        if ( !on && ((unit.On & bit) || started) )
            SFXEngine::SFXe.stopSound(&carrier, slot);
        else if ( on && loop && !(unit.On & bit) && !started )
            SFXEngine::SFXe.startSound(&carrier, slot);
    }

    unit.On = info.SoundsOn;
}

void FrameSounds::Take(const Frame &frame, bool oneShots, const Drawn &drawn)
{
    for (size_t i = 0; i < frame.Units.size(); i++)
    {
        const Frame::Unit &u = frame.Units[i];
        const Frame::UnitInfo *info = frame.InfoAt(i);

        // The unit driven here as the frame drawn has it
        if ( !info || u.Id == drawn.Driven )
            continue;

        TakeUnit(Track(u), &u, *info, frame.Step, oneShots);
    }

    if ( oneShots && drawn.Voices >= 0 )
    {
        const Frame::Player *local = frame.FindPlayer(frame.LocalPlayer);
        int localOwner = local ? local->Owner : -1;

        for ( const StepMessage &msg : frame.Messages )
        {
            if ( msg.For(drawn.Voices, localOwner) )
                Say(frame, msg);
        }
    }
}

void FrameSounds::Resync(const Frame &frame)
{
    for (size_t i = 0; i < frame.Units.size(); i++)
    {
        const Frame::UnitInfo *info = frame.InfoAt(i);

        if ( !info )
            continue;

        Unit &unit = Track(frame.Units[i]);
        TSndCarrier &carrier = unit.Carrier;

        // How fast it went before isn't known
        unit.Stepped = false;
        TakeMove(unit, frame.Units[i], frame.Step);

        unit.Seen = info->SoundStarts;
        unit.Heard = info->SoundStarts;
        unit.HeardUntil = 0;
        unit.On = info->SoundsOn;

        for (size_t slot = 0; slot < std::min(carrier.Sounds.size(), (size_t)TSndCarrier::DecidedSounds); slot++)
        {
            if ( (info->SoundsOn & (1 << slot)) && carrier.Sounds[slot].IsLoop() )
            {
                if ( !carrier.Sounds[slot].IsEnabled() )
                    SFXEngine::SFXe.startSound(&carrier, slot);
            }
            else
            {
                SFXEngine::SFXe.stopSound(&carrier, slot);
            }
        }
    }

    _world->_voiceMessage.Reset();
}

// As the game says a message (NC_STACK_ypaworld::VoiceMessagePlayMsg), from
// the unit that sent it, or else from the player who played it
void FrameSounds::Say(const Frame &frame, const StepMessage &msg)
{
    TSingleVoiceMessage &voice = _world->_voiceMessage;

    if ( voice.Priority >= 0 && voice.Priority >= msg.Priority )
        return;

    const Frame::Player *local = frame.FindPlayer(frame.LocalPlayer);
    uint32_t id = msg.Unit;

    if ( !id && local )
        id = local->HostStation ? local->HostStation : local->Unit;

    const Frame::Unit *u = frame.FindUnit(id);

    if ( !u )
        return;

    int priority = msg.Priority;
    std::string file = _world->VoiceMessageFile(msg.Id, u->Type == BACT_TYPES_MISSLE ? -1 : u->Vehicle, msg.Unit != 0, priority);

    if ( file.empty() )
        return;

    _world->VoiceMessagePlayFile(file, NULL, priority);

    _voiceUnit = id;
    _voiceOwn = local && id == local->HostStation;
    voice.Carrier.Position = NC_STACK_ypaworld::VoicePosition(_listener, vec3d(u->Position), _voiceOwn);
}

mat3x3 FrameSounds::Play(const Frame &frame, const FrameSource &source, const Drawn &drawn)
{
    SFXEngine &sfx = SFXEngine::SFXe;

    // Sounds go by real time, as long as it plays on
    int32_t ticks = drawn.Paused ? 0 : std::max(0, drawn.RealTicks);

    // Further than units go in the steps passed is no move but a jump
    uint32_t passed = _started && frame.Step > _step ? frame.Step - _step : 1;
    double maxMove = Frame::MaxStepMove * passed;

    vec3d listenerVelocity;
    vec3d moved = drawn.Position - _listener;

    if ( _listenerPlaced && ticks > 0 && !drawn.Cut && !drawn.Jumped && drawn.Viewer == _viewer && moved.length() <= maxMove )
        listenerVelocity = Velocity(moved, ticks);

    _listener = drawn.Position;
    _listenerPlaced = true;
    _viewer = drawn.Viewer;

    sfx.BeginSoundFrame(ticks, drawn.Position, listenerVelocity, drawn.Rotation);

    // What the steps passed started and stopped
    if ( !drawn.Paused )
    {
        if ( !_started || drawn.Jumped || frame.Step < _step || frame.Step - _step > MaxStepsTaken )
        {
            Resync(frame);
        }
        else
        {
            // What plays once comes from steps taken one after the other: the
            // starts of steps passed without frames are old by then
            uint32_t taken = _step;

            for (uint32_t step = _step + 1; step <= frame.Step; step++)
            {
                const Frame *f = source.StepFrame(step);

                if ( !f && step == frame.Step )
                    f = &frame;

                if ( !f )
                    continue;

                Take(*f, drawn.Rate <= MaxStartRate && frame.Step - step <= MaxStartLag && step == taken + 1, drawn);
                taken = step;
            }
        }

        if ( drawn.Driven )
        {
            const Frame::Unit *u = frame.FindUnit(drawn.Driven);
            const Frame::UnitInfo *info = frame.FindInfo(drawn.Driven);

            if ( u && info )
                TakeUnit(Track(*u), NULL, *info, frame.Step, drawn.Rate <= MaxStartRate);
        }

        _step = frame.Step;
        _started = true;
    }

    // Units gone are no longer heard
    for (auto it = _units.begin(); it != _units.end(); )
    {
        if ( !frame.FindUnit(it->first) )
        {
            sfx.StopCarrier(&it->second.Carrier);
            it = _units.erase(it);
        }
        else
        {
            it++;
        }
    }

    // Where they're drawn, moving as they're drawn moving, their engines as
    // the game had them
    for (size_t i = 0; i < frame.Units.size(); i++)
    {
        const Frame::Unit &u = frame.Units[i];
        const Frame::UnitInfo *info = frame.InfoAt(i);
        auto it = _units.find(u.Id);

        if ( !info || it == _units.end() )
            continue;

        Unit &unit = it->second;

        if ( drawn.Paused )
        {
            unit.Placed = false;
            continue;
        }

        bool viewed = u.Id == drawn.Viewer;
        vec3d position(u.Position);

        if ( viewed )
            position += vec3d(u.Rotation.AxisY()) * ViewerSoundOffset;

        vec3d velocity;
        vec3d unitMoved = position - unit.Position;

        if ( unit.Placed && ticks > 0 && !drawn.Jumped && viewed == unit.Viewed && unitMoved.length() <= maxMove )
            velocity = Velocity(unitMoved, ticks);

        unit.Position = position;
        unit.Placed = true;
        unit.Viewed = viewed;

        TSndCarrier &carrier = unit.Carrier;
        carrier.Position = position;
        carrier.Vector = velocity;

        if ( !carrier.Sounds.empty() )
        {
            carrier.Sounds[0].Pitch = info->HasEnginePitch ? info->EnginePitch : unit.EnginePitch;
            carrier.Sounds[0].Volume = info->EngineVolume;
        }

        sfx.UpdateSoundCarrier(&carrier);
    }

    if ( !drawn.Paused )
    {
        // The message said, heard as the game has it heard
        TSingleVoiceMessage &voice = _world->_voiceMessage;

        if ( voice.Priority >= 0 )
        {
            const Frame::Unit *u = frame.FindUnit(_voiceUnit);
            const Frame::UnitInfo *info = frame.FindInfo(_voiceUnit);

            if ( u && (!info || info->Status != BACT_STATUS_DEAD) )
            {
                voice.Carrier.Position = NC_STACK_ypaworld::VoicePosition(drawn.Position, vec3d(u->Position), _voiceOwn);
                voice.Carrier.Vector = listenerVelocity;
            }

            if ( voice.Carrier.Sounds[0].IsEnabled() )
                sfx.UpdateSoundCarrier(&voice.Carrier);
            else
                voice.Reset();
        }

        // The interface's own, where the player is
        if ( drawn.Interface && _world->_GameShell )
        {
            _world->_GameShell->samples1_info.Position = drawn.Position;
            sfx.UpdateSoundCarrier(&_world->_GameShell->samples1_info);
        }
    }

    return sfx.EndSoundFrame();
}

}
