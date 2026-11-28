#include <algorithm>
#include <map>

#include "prediction.h"
#include "consts.h"
#include "../yw.h"
#include "../ypamissile.h"
#include "../log.h"

namespace World
{

// When the game hasn't sent the unit for this many steps, it's no longer the
// player's to drive
static const uint32_t MaxStepsWithoutGame = 30;

// The controls kept: the game is never further behind than that
static const size_t MaxSteered = 2 * CVStepsPerSecond;

// Where the game had the unit other than where it was driven here, it's
// drawn as it was, nearer each step by this much of the way, unless that's
// further than this
static const double CorrectionKept = 0.8;
static const double MaxCorrection = 200.0;

Prediction::Prediction(NC_STACK_ypaworld *world, const State::Schema &unitSchema)
: _world(world), _maker(State::MakeSchema(world, State::PART_VIEW), true)
{
    _possible = State::WriteSchema(State::MakeUnitSchema(world)) == State::WriteSchema(unitSchema);

    if ( !_possible )
        ypa_log_out("Prediction: the game's units have other fields than here: the unit played is shown as the game sends it\n");
}

Prediction::~Prediction()
{
    if ( _corrections )
        ypa_log_out("Prediction: %u steps the game sent, %.1f off on average from where they were driven here, %.1f at most\n",
                    _corrections, _errorSum / _corrections, _errorMax);

    Drop();
}

// A unit gone from here: not one that died, as the game would have it die
static void DeleteUnit(NC_STACK_ypabact *unit)
{
    unit->_status_flg |= BACT_STFLAG_DEATH1;
    unit->Delete();
}

void Prediction::Drop()
{
    if ( _unit )
        DeleteUnit(_unit);

    _unit = NULL;
    _kind = 0;
    _id = 0;
}

uint32_t Prediction::UnitId() const
{
    if ( !_unit || _overInGame || _sinceGame > MaxStepsWithoutGame )
        return 0;

    return Drivable(_unit->_status) ? _id : 0;
}

void Prediction::FromGame(const ControlledUnit &unit)
{
    if ( !_possible )
        return;

    // Where it's drawn now, to go on from there
    bool driven = UnitId() && unit.Id == _id;
    vec3d drawnAt = vec3d(_now.Units.empty() ? vec3f() : _now.Units.front().Position) + _correction;

    if ( !_unit || unit.Kind != _kind || unit.Id != _id )
    {
        Drop();

        _unit = _world->NewUnitObject(unit.Kind - State::KIND_UNIT);

        if ( !_unit )
            return;

        _unit->_gid = unit.Id;
        _kind = unit.Kind;
        _id = unit.Id;
    }

    // All of it as the game had it, its clock by the game's time then
    std::map<uint32_t, NC_STACK_ypabact *> units = {{unit.Id, _unit}};

    State::Visitor v(State::Visitor::READ, _world, State::PART_ALL);
    v.SetUnits(&units);
    v.SetData(&unit.Fields);
    v.SetTime(unit.Time);
    _unit->VisitState(v);

    if ( !v.ReadAll() )
    {
        ypa_log_out("Prediction: the unit played doesn't read: it's shown as the game sends it\n");
        Drop();
        _possible = false;
        return;
    }

    // Going on, as the game sends only those
    _overInGame = false;

    // The units it refers to aren't here
    if ( _unit->_primTtype == BACT_TGT_TYPE_UNIT && !_unit->_primT.pbact )
        _unit->_primTtype = BACT_TGT_TYPE_NONE;

    if ( _unit->_secndTtype == BACT_TGT_TYPE_UNIT && !_unit->_secndT.pbact )
        _unit->_secndTtype = BACT_TGT_TYPE_NONE;

    _unit->_attackersList.remove_if([](const TBactAttacker &a) { return !a.attacker; });

    _time = unit.Time;
    _sinceGame = 0;

    // How far the game had it from where it was here after the same
    // controls; those the game went by are done with
    while ( !_steered.empty() && _steered.front().Controls.Number <= unit.Controls )
    {
        if ( _steered.front().Controls.Number == unit.Controls && _steered.front().Driven )
        {
            double error = (_steered.front().Position - _unit->_position).length();
            _corrections++;
            _errorSum += error;
            _errorMax = std::max(_errorMax, error);
        }

        _steered.pop_front();
    }

    MakeFrame(_now);
    _before = _now;

    if ( !UnitId() )
        return;

    // On from there by those it hadn't gone by yet
    for ( Steered &s : _steered )
    {
        StepUnit(s.Controls);
        s.Driven = true;
        s.Position = _unit->_position;
    }

    _correction = vec3d();

    if ( driven && !_now.Units.empty() )
    {
        _correction = drawnAt - vec3d(_now.Units.front().Position);

        if ( _correction.length() > MaxCorrection )
            _correction = vec3d();
    }
}

void Prediction::Steer(const PlayerControls &controls, const Frame &drawn, uint32_t player)
{
    _steered.emplace_back();
    _steered.back().Controls = controls;

    while ( _steered.size() > MaxSteered )
        _steered.pop_front();

    _sinceGame++;
    _correction *= CorrectionKept;

    // The game destroyed it, it beams away or the player looks from a
    // missile it fired: it's drawn as the game has it, until the game sends
    // it again driven
    if ( _unit && drawn.DrivenBy(player) != _id )
        _overInGame = true;

    if ( UnitId() )
    {
        StepUnit(controls);
        _steered.back().Driven = true;
        _steered.back().Position = _unit->_position;
    }
}

void Prediction::StepUnit(const PlayerControls &controls)
{
    // Only as it goes on as it's steered: it died here, as when it crashed
    // (which the game decides), it's left as it is until the game sends it
    if ( !Drivable(_unit->_status) )
        return;

    TInputState input;
    input.Period = CVStepTicks;
    controls.To(input);

    _time += CVStepTicks;

    update_msg msg;
    msg.gTime = _time;
    msg.frameTime = CVStepTicks;
    msg.inpt = &input;

    _unit->PredictStep(&msg);

    // What it fired is the game's: missiles, and machine guns' hits, are
    // gone as they come
    for ( NC_STACK_ypamissile *missile : _unit->_missiles_list )
        DeleteUnit(missile);

    _unit->_missiles_list.clear();

    _before = std::move(_now);
    MakeFrame(_now);
}

// The unit as frames have it, at the game's time it's driven to, as the
// game's view of it has it, and the camera of the player who drives it
void Prediction::MakeFrame(Frame &out) const
{
    out = Frame();
    out.Time = _time;

    State::Visitor v(State::Visitor::WRITE, _world, State::PART_VIEW);
    v.SetTime(_time);
    _unit->VisitState(v);

    std::vector<Frame::Sector> sectors;
    _maker.Add(out, sectors, _kind, _id, v.Out());

    // Its engine's pitch as it set it going
    if ( !out.Infos.empty() && !_unit->_soundcarrier.Sounds.empty() )
    {
        out.Infos.front().HasEnginePitch = true;
        out.Infos.front().EnginePitch = _unit->_soundcarrier.Sounds[0].Pitch;
    }

    Frame::Player p;
    p.Unit = p.Controls = _id;

    vec3d position;
    mat3x3 rotation;
    _unit->CameraPose(position, rotation);
    p.CameraPosition = vec3f(position);
    p.CameraRotation = mat3x3f(rotation);
    out.Players.push_back(p);
}

uint32_t Prediction::Apply(Frame &frame, uint32_t player, float fraction)
{
    uint32_t id = UnitId();

    // While the frame has the player driving it, as they drive it here
    if ( !id || frame.DrivenBy(player) != id || _now.Units.empty() || _now.Infos.empty() || _before.Units.empty() )
        return 0;

    auto u = std::lower_bound(frame.Units.begin(), frame.Units.end(), id, [](const Frame::Unit &u, uint32_t id) { return u.Id < id; });
    auto p = std::find_if(frame.Players.begin(), frame.Players.end(), [player](const Frame::Player &p) { return p.Id == player; });
    Frame::UnitInfo &info = frame.Infos[u - frame.Units.begin()];

    // It and the camera in between the last two steps, as frames draw units
    // and cameras between theirs
    Frame between;
    Frame::Between(_before, _now, std::max(0.0f, std::min(fraction, 1.0f)), between);

    vec3f correction(_correction);
    u->Position = between.Units.front().Position + correction;
    u->Rotation = between.Units.front().Rotation;
    p->CameraPosition = between.Players.front().CameraPosition + correction;
    p->CameraRotation = between.Players.front().CameraRotation;

    // Its gun, its weapons' reload and the look it has firing, as the last
    // step left them, its clock by the frame's time
    const Frame::UnitInfo &last = _now.Infos.front();
    u->Look = _now.Units.front().Look;
    info.GunAngle = last.GunAngle;
    info.GunLeftRight = last.GunLeftRight;
    info.ClockStart = last.ClockStart + (frame.Time - _now.Time);
    info.WeaponTime = last.WeaponTime;
    info.SalveCounter = last.SalveCounter;

    // What it sounds like as it's driven here
    info.HasSounds = last.HasSounds;
    info.SoundsOn = last.SoundsOn;
    info.SoundStarts = last.SoundStarts;
    info.EngineVolume = last.EngineVolume;
    info.HasEnginePitch = last.HasEnginePitch;
    info.EnginePitch = last.EnginePitch;

    return id;
}

}
