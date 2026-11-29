#ifndef SKLT_H_INCLUDED
#define SKLT_H_INCLUDED

#include "skeleton.h"

class NC_STACK_sklt: public NC_STACK_skeleton
{
public:
    virtual size_t LoadingFromIFF(IFFile **file) override;
    virtual size_t func6(IFFile **file);
    virtual rsrc * CreateResource(IDVList &stak) override;
    virtual size_t SaveResource(TSaveResourceParams *arg) override;

    NC_STACK_sklt() {};
    virtual ~NC_STACK_sklt() {};
    
    virtual const std::string ClassName() const override {
        return __ClassName;
    };

    //Data
    static constexpr const char * __ClassName = "sklt.class";
};

#endif // SKLT_H_INCLUDED
