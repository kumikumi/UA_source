#ifndef WAV_H_INCLUDED
#define WAV_H_INCLUDED

#include "sample.h"

class NC_STACK_wav: public NC_STACK_sample
{
public:
    virtual rsrc * CreateResource(IDVList &stak) override;

    NC_STACK_wav() {
    };
    virtual ~NC_STACK_wav() {};
    
    virtual const std::string ClassName() const override {
        return __ClassName;
    };

    //Data
    static constexpr const char * __ClassName = "wav.class";
};

#endif // WAV_H_INCLUDED
