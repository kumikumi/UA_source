#ifndef ENGINE_MILES_H_INCLUDED
#define ENGINE_MILES_H_INCLUDED

#include <array>
#include "gfx.h"
#include "../wrapal.h"

#define AUDIO_CHANNELS   16

struct TSndCarrier;

struct TSndFXParam
{
    int time = 0;
    int slot = 0;
    float mag0 = 0.0;
    float mag1 = 0.0;
};

struct TSndFxPosParam : TSndFXParam
{
    float mute = 0.0;
    vec3d pos;
};

struct TSampleData
{
    void *Data = NULL;
    int bufsz = 0;
    int Type = 0;
    int SampleRate = 0;
    int Flags = 0;
    std::vector<uint8_t> _Buffer;
};

struct TSampleParams
{
    TSampleData *Sample = NULL;
    uint8_t Loop = 0;
    int16_t Vol = 0;
    int SampleRate = 0;
    size_t Offset = 0;
    int SampleCnt = 0;
    int rlOffset = 0;
    int rlSmplCnt = 0;
};

struct TSoundSource
{
    enum Flags
    {
        FLAG_LOOP     = (1 << 0),
        FLAG_ENABLED  = (1 << 1),
        FLAG_PLAY     = (1 << 2),
        
        FLAG_PFX      = (1 << 3),
        FLAG_PFXEN    = (1 << 4),
        FLAG_PFXPL    = (1 << 5),
        
        FLAG_SHK      = (1 << 6),
        FLAG_SHKEN    = (1 << 7),
        FLAG_SHKPL    = (1 << 8),
        
        FLAG_FRAGM    = (1 << 9),
    };
    
    
    TSampleData *PSample = NULL;
    TSndFXParam *PPFx = NULL;
    TSndFxPosParam *PShkFx = NULL;
    std::vector<TSampleParams> *PFragments = NULL;
    int16_t Volume = 0;
    uint16_t Flags = 0;
    int Pitch = 0;
    TSndCarrier *PCarrier = NULL;
    int16_t Priority = 0;
    size_t CurrentFrag = 0;
    size_t StartTime = 0;
    float PFxMag = 0.0;
    float ShkMag = 0.0;
    int16_t ResultVol = 0;
    int16_t ResultPan = 0;
    int ResultRate = 0;
    
    inline bool IsLoop()
    {
        return (Flags & FLAG_LOOP) != 0;
    }
    
    inline bool IsEnabled()
    {
        return (Flags & FLAG_ENABLED) != 0;
    }
    
    inline bool IsPlay()
    {
        return (Flags & FLAG_PLAY) != 0;
    }
    
    inline bool IsPFx()
    {
        return (Flags & FLAG_PFX) != 0;
    }
    
    inline bool IsPFxEnabled()
    {
        return (Flags & FLAG_PFXEN) != 0;
    }
    
    inline bool IsPFxPlay()
    {
        return (Flags & FLAG_PFXPL) != 0;
    }
    
    inline bool IsShk()
    {
        return (Flags & FLAG_SHK) != 0;
    }
    
    inline bool IsShkEnabled()
    {
        return (Flags & FLAG_SHKEN) != 0;
    }
    
    inline bool IsShkPlay()
    {
        return (Flags & FLAG_SHKPL) != 0;
    }
    
    inline bool IsFragmented()
    {
        return (Flags & FLAG_FRAGM) != 0;
    }
    
    
    
    inline void SetLoop(bool en)
    {
        if (en)
            Flags |= FLAG_LOOP;
        else
            Flags &= ~FLAG_LOOP;
    }
    
    inline void SetEnabled(bool en)
    {
        if (en)
            Flags |= FLAG_ENABLED;
        else
            Flags &= ~FLAG_ENABLED;
    }
    
    inline void SetPlay(bool en)
    {
        if (en)
            Flags |= FLAG_PLAY;
        else
            Flags &= ~FLAG_PLAY;
    }
    
    inline void SetPFx(bool en)
    {
        if (en)
            Flags |= FLAG_PFX;
        else
            Flags &= ~FLAG_PFX;
    }
    
    inline void SetPFxEnable(bool en)
    {
        if (en)
            Flags |= FLAG_PFXEN;
        else
            Flags &= ~FLAG_PFXEN;
    }
    
    inline void SetPFxPlay(bool en)
    {
        if (en)
            Flags |= FLAG_PFXPL;
        else
            Flags &= ~FLAG_PFXPL;
    }
    
    inline void SetShk(bool en)
    {
        if (en)
            Flags |= FLAG_SHK;
        else
            Flags &= ~FLAG_SHK;
    }
    
    inline void SetShkEnable(bool en)
    {
        if (en)
            Flags |= FLAG_SHKEN;
        else
            Flags &= ~FLAG_SHKEN;
    }
    
    inline void SetShkPlay(bool en)
    {
        if (en)
            Flags |= FLAG_SHKPL;
        else
            Flags &= ~FLAG_SHKPL;
    }
    
    inline void SetFragmented(bool en)
    {
        if (en)
            Flags |= FLAG_FRAGM;
        else
            Flags &= ~FLAG_FRAGM;
    }
    
    TSoundSource(TSndCarrier *parent)
    : PCarrier(parent)
    {}
};

struct TSndCarrier
{
    // The sounds the game's decisions are kept of: as many as a unit has
    static constexpr size_t DecidedSounds = 12;

    vec3d Position;
    vec3d Vector;
    std::vector<TSoundSource> Sounds;

    // What the game decided of its sounds, apart from how they play here or
    // whether anything plays at all: those it has on (started and not
    // stopped since), and how many times it started each, counting round.
    // A unit's view has them, so that a game watched elsewhere is heard as
    // it was played.
    uint16_t On = 0;
    std::array<uint8_t, DecidedSounds> Starts = {};

    void Clear()
    {
        Position = vec3d();
        Vector = vec3d();
        Sounds.clear();
        On = 0;
        Starts = {};
    }
    
    void Resize(size_t sz)
    {
        Clear();
        
        for(size_t i = 0; i < sz; i++)
            Sounds.emplace_back(this);
    }
};

class SFXEngine
{
public:
    // Without a device, none to open or none asked for, nothing plays:
    // there are no channels, and digDriver is NULL
    int init(bool openDevice = true);
    void deinit();

    void setMasterVolume(int);
    void setReverseStereo(bool);

    // How many sounds play at once, 1 to AUDIO_CHANNELS
    void SetChannels(int count);
    int GetChannels() const { return audio_channels; };

    int getMasterVolume();


    void startSound(TSndCarrier *smpls, size_t id);
    void stopSound(TSndCarrier *smpls, size_t);

    // Plays again the looping sounds the game has on, as after they were
    // read back with the rest of a unit: none of those that play once
    void ResumeLoops(TSndCarrier *smpls);
    void StopCarrier(TSndCarrier *smpls);
    void StopSource(TSoundSource *snd);
    void StopPlayingSounds();
    
    void ForceStopSource(TSndCarrier *smpls, size_t id)
    {
        if (id < smpls->Sounds.size())
            StopSource(&smpls->Sounds.at(id));
    }

    void SetMusicVolume(int vol);
    void SetMusicIgnoreCommandsFlag(bool flag);
    void SetMusicTrack(int trackID, int minDelay, int maxDelay);
    void StopMusicTrack(bool reset = true);
    void PlayMusicTrack();

    void UpdateSoundCarrier(TSndCarrier *smpls);
    const mat3x3 &EndSoundFrame(); //Update sounds and return shake matrix

    void BeginSoundFrame(int dtime, const vec3d &pos, const vec3d &velocity, const mat3x3 &rotation);
    TSoundSource *SndGetTopShake();

protected:

    float audio_rnd();
    void EnableSource(TSoundSource *smpl); // To play from now on
    void audio_InsertSoundSource(TSoundSource *smpl);
    int FindFragmentAt(TSoundSource *smpl, int elapsed, int *fragTime);
    void SoundCarrierProcessSounds(TSndCarrier *smpls, float distance);
    void audio_InsertPalFX(TSoundSource *smpl);
    void SoundCarrierProcessPFx(TSndCarrier *smpls, float distance);
    void InsertShakeFX(TSoundSource *smpl);
    void SoundCarrierProcessShake(TSndCarrier *smpls, float distance);
    void FreeEndedChannels();
    void AssignFreeChannels();
    void CalcPlayParams(TSoundSource *smpl);
    void StartChannel(int id, TSoundSource *smpl);
    void UpdateChannels();
    void UpdatePaletteEffects();
    void UpdateShake();
    void UpdateMusic();

    static void sound_eos_clbk(void *_smpl);

private:
    SFXEngine() {}; // Private constructor for only one instance declared in this class

public:
    struct TSoundChannel
    {
        walsmpl *hSample;
        TSoundSource *sndSouce;

        TSoundChannel()
        {
            hSample = NULL;
            sndSouce = NULL;
        }
    };

    waldev *digDriver;
    int audio_volume;
    int audio_channels;
    int audio_num_palfx;
    int audio_num_shakefx;
    std::array<TSoundChannel, AUDIO_CHANNELS> snd_channels;
    std::array<TSoundSource *, AUDIO_CHANNELS> soundSources = Common::ArrayInit<TSoundSource *, AUDIO_CHANNELS>(NULL);
    std::array<TSoundSource *, 8> palFXs = Common::ArrayInit<TSoundSource *, 8>(NULL);
    std::array<TSoundSource *, 4> ShakeFXs = Common::ArrayInit<TSoundSource *, 4>(NULL);
    bool audio_rev_stereo;
    int palFxCleared;
    size_t currentTime;
    int audioRndIndex;
    float audioRndTable[64];
    vec3d listenerPos;
    vec3d listenerVelocity;
    mat3x3 listenerRotation;
    mat3x3 shakeMatrix;

    walmus *musPlayer;
    bool musWait;
    bool musOn;
    size_t musWaitSTime;
    size_t musWaitDelay;
    int musMinDelay;
    int musMaxDelay;
    int musTrack;
    
    WALStream *AudioStream;

public:
    static SFXEngine SFXe;
};

#endif // ENGINE_MILES_H_INCLUDED
