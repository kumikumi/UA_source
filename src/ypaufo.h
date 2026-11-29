#ifndef YUFO_H_INCLUDED
#define YUFO_H_INCLUDED

#include "nucleas.h"
#include "ypabact.h"

class NC_STACK_ypaufo: public NC_STACK_ypabact
{
public:
    virtual size_t Init(IDVList &stak) override;
    virtual size_t Deinit() override;
    virtual size_t SetParameters(IDVList &stak) override;
    virtual void AI_layer3(update_msg *arg) override;
    virtual void User_layer(update_msg *arg) override;
    virtual void Move(move_msg *arg) override;
    static int EnginePitch(const EngineSpecs &engine, const TSampleData *sample, float speed);
    virtual size_t SetPosition(TUnitPlacement *arg) override;
    virtual void Renew() override;
    virtual void VisitInternal(World::State::Visitor &v) override;

    NC_STACK_ypaufo() 
    {
        _ufoTogo        = 0.0;
        _ufoTogoRisidue = 0.0;
        _ufoBoost       = 0.0;
        _ufoProcAngle   = 0.0;
        _ufoFlags       = 0;
    };
    virtual ~NC_STACK_ypaufo() {};
    
    virtual const std::string ClassName() const override {
        return __ClassName;
    };

    enum UFO_ATT
    {
        UFO_ATT_TOGO = 0x80002000
    };

    virtual void setBACT_inputting(bool inpt, World::Player *player) override;
    virtual void setUFO_togo(int);

    virtual int getUFO_togo();

    //Data
    static constexpr const char * __ClassName = "ypaufo.class";

    
    float _ufoTogo        = 0.0;
    float _ufoTogoRisidue = 0.0;
    float _ufoBoost       = 0.0;
    float _ufoProcAngle   = 0.0;
    int   _ufoFlags       = 0;
};

#endif // YUFO_H_INCLUDED
