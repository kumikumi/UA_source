#ifndef WINTIMER_H_INCLUDED
#define WINTIMER_H_INCLUDED

#include "itimer.h"

class NC_STACK_wintimer: public NC_STACK_itimer
{
public:
    virtual int ElapsedTicks() override;

    NC_STACK_wintimer() {};
    virtual ~NC_STACK_wintimer() {};
    
    virtual const std::string ClassName() const override {
        return __ClassName;
    };

    //Data
    static constexpr const char * __ClassName = "wintimer.class";

public:
    uint32_t ticks = 0;
};

#endif // WINTIMER_H_INCLUDED
