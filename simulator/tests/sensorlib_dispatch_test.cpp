// Exercise the pinned library's GCC 8 branch even on a recent host compiler.
#ifndef USE_CUSTOM_VECTOR
#define USE_CUSTOM_VECTOR
#endif
#include <bosch/BoschParseCallbackManager.hpp>
#include <cassert>

static void count(uint8_t, uint8_t*, uint32_t bytes, uint64_t*, void* user){
    assert(bytes==1 || bytes==64);
    ++*static_cast<unsigned*>(user);
}

int main(){
    BoschParseCallbackManager callbacks;
    unsigned accel=0,motion=0;
    uint8_t data[64]{};
    uint64_t timestamp=0;
    assert(callbacks.add(1,count,&accel));
    for(unsigned i=0;i<1000;++i){
        assert(callbacks.add(143,count,&motion));
        callbacks.call(143,data,1,&timestamp);
        assert(motion==i+1 && accel==i);
        callbacks.call(1,data,sizeof(data),&timestamp);
        assert(accel==i+1 && motion==i+1);
        assert(callbacks.remove(143,count));
        callbacks.call(143,data,1,&timestamp);
        assert(motion==i+1);
    }
}
