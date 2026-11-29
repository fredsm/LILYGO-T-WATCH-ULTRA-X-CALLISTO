#include "image.h"
#include <cstring>
#include <string_view>
namespace twatch::addons::native {
namespace {
uint16_t u16(const uint8_t* p){return uint16_t(p[0])|uint16_t(p[1])<<8;}
uint32_t u32(const uint8_t* p){return uint32_t(p[0])|uint32_t(p[1])<<8|uint32_t(p[2])<<16|uint32_t(p[3])<<24;}
bool range(size_t size,uint32_t offset,uint32_t bytes){return offset<=size&&bytes<=size-offset;}
bool power2(uint32_t v){return !v||!(v&(v-1));}
struct Section {uint32_t name,type,flags,addr,off,size,link,info,align,entsize;};
struct Reader {
    const uint8_t* data;size_t size;uint32_t shoff;uint16_t count,strings;
    Section section(unsigned i)const{
        auto p=data+shoff+i*40;
        return {u32(p),u32(p+4),u32(p+8),u32(p+12),u32(p+16),u32(p+20),u32(p+24),u32(p+28),u32(p+32),u32(p+36)};
    }
    bool str(Section table,uint32_t off,std::string_view& out)const{
        out={};if(table.type!=3||!range(size,table.off,table.size)||off>=table.size)return false;
        auto* p=reinterpret_cast<const char*>(data+table.off+off);
        auto remaining=table.size-off;
        auto* e=static_cast<const char*>(std::memchr(p,0,remaining<129?remaining:129));
        if(!e)return false;
        out={p,size_t(e-p)};return true;
    }
    bool name(Section s,std::string_view& out)const{return str(section(strings),s.name,out);}
};
bool loaded(std::string_view n,Section s){
    if(!(s.flags&2)||!s.size)return false;
    if(n==".text")return s.type==1&&(s.flags&4)&&!(s.flags&1);
    if(n==".bss")return s.type==8&&(s.flags&1)&&!(s.flags&4);
    if(n==".rodata"||n==".got.loc"||n==".data"||n==".data.rel.ro")return s.type==1&&!(s.flags&4);
    return false;
}
bool contains(Section s,uint32_t addr,uint32_t len){return addr>=s.addr&&addr-s.addr<=s.size&&len<=s.size-(addr-s.addr);}
bool mapped(const Reader& r,uint32_t addr,uint32_t len,Section* out=nullptr){
    for(unsigned i=1;i<r.count;++i){auto s=r.section(i);std::string_view n;
        if(r.name(s,n)&&loaded(n,s)&&contains(s,addr,len)){if(out)*out=s;return true;}}
    return false;
}
bool symbol_table(Section s){return s.type==2||s.type==11;}
bool meta(std::string_view n,Section s){
    // Loader ignores metadata; never allow arbitrary writable/executable
    // alloc sections, dynamic dependencies, TLS or lifecycle arrays.
    if(s.flags&5)return false;
    return (n==".dynsym"&&s.type==11)||(n==".dynstr"&&s.type==3)||
           (n==".hash"&&s.type==5)||(n==".gnu.hash"&&s.type==0x6ffffff6)||
           (s.type==4&&n.substr(0,5)==".rela")||(n==".note.gnu.build-id"&&s.type==7);
}
}
const char* message(ImageResult rc){
    switch(rc){case ImageResult::Ok:return "OK";case ImageResult::Header:return "Invalid ELF header";case ImageResult::Bounds:return "ELF offset out of bounds";
    case ImageResult::Target:return "Not little-endian Xtensa ELF32 ET_DYN";case ImageResult::Limit:return "Native image budget exceeded";
    case ImageResult::Section:return "Unsupported or overlapping ELF section";case ImageResult::Symbol:return "Malformed ELF symbol";
    case ImageResult::Import:return "Native host imports forbidden";case ImageResult::Relocation:return "Unsupported or invalid native relocation";}
    return "Unknown native image error";
}
ImageResult validate(const uint8_t* p,size_t n,size_t budget,ImageInfo& out){
    out={};if(!p||n<52)return ImageResult::Header;
    if(!budget||budget>max_image_bytes||n>max_image_bytes)return ImageResult::Limit;
    if(std::memcmp(p,"\x7f""ELF",4)||p[6]!=1||u32(p+20)!=1||u16(p+40)!=52)return ImageResult::Header;
    if(p[4]!=1||p[5]!=1||u16(p+16)!=3||u16(p+18)!=94)return ImageResult::Target;
    uint32_t entry=u32(p+24),phoff=u32(p+28),shoff=u32(p+32);
    unsigned phnum=u16(p+44),shnum=u16(p+48),shstr=u16(p+50);
    if(!entry||!phnum||phnum>16||u16(p+42)!=32||shnum<2||shnum>96||u16(p+46)!=40||!shstr||shstr>=shnum)return ImageResult::Header;
    if(!range(n,phoff,phnum*32)||!range(n,shoff,shnum*40))return ImageResult::Bounds;
    bool exec_segment=false,empty_dynamic=false;uint32_t dynamic_addr=0;
    for(unsigned i=0;i<phnum;++i){
        auto h=p+phoff+i*32;auto type=u32(h),off=u32(h+4),addr=u32(h+8),file=u32(h+16),mem=u32(h+20),flags=u32(h+24),align=u32(h+28);
        if(!range(n,off,file)||file>mem||mem>UINT32_MAX-addr||!power2(align))return ImageResult::Bounds;
        if(type==3||type==7)return ImageResult::Import; // PT_INTERP, PT_TLS
        if(type==2){ // project_elf strips .dynamic, retaining an empty header
            if(file||mem||empty_dynamic)return ImageResult::Import;
            empty_dynamic=true;dynamic_addr=addr;
        }
        if(type==1&&(flags&1)&&!(flags&2)&&entry>=addr&&entry-addr<mem)exec_segment=true;
    }
    if(!exec_segment)return ImageResult::Section;
    Reader r{p,n,shoff,uint16_t(shnum),uint16_t(shstr)};
    auto z=r.section(0);if(z.name||z.type||z.flags||z.addr||z.off||z.size||z.link||z.info||z.align||z.entsize)return ImageResult::Section;
    auto st=r.section(shstr);if(st.type!=3||!st.size||!range(n,st.off,st.size)||p[st.off]!=0)return ImageResult::Section;
    ImageInfo info{entry,u32(p+36),0,0};uint32_t first=UINT32_MAX,last=0;bool text=false,reserved_got=false;
    for(unsigned i=1;i<shnum;++i){
        auto s=r.section(i);std::string_view name;
        if(!r.name(s,name)||name.empty()||s.link>=shnum||!power2(s.align)||s.align>4096)return ImageResult::Section;
        if(s.type!=8&&!range(n,s.off,s.size))return ImageResult::Bounds;
        if(s.type==6||s.type==9||s.type==14||s.type==15||s.type==16||(s.flags&0x400)||name==".ctors"||name==".dtors")return ImageResult::Section;
        if(s.flags&2){
            if(!s.size)continue;
            if(!loaded(name,s)){
                // Xtensa GNU ld emits a single reserved .got word pointing
                // at the stripped .dynamic segment. The application loader
                // ignores it; never map it or permit relocations into it.
                if(name==".got"){
                    if(reserved_got||!empty_dynamic||s.type!=1||s.flags!=3||
                       s.size!=4||s.align!=4||(s.addr&3)||s.link||s.info||s.entsize||
                       s.addr>UINT32_MAX-4||u32(p+s.off)!=dynamic_addr)return ImageResult::Section;
                    reserved_got=true;
                    // Reject any overlap with mapped sections (even if .got
                    // comes before them in the section table).
                    for(unsigned j=1;j<shnum;++j){auto q=r.section(j);std::string_view qn;
                        if(r.name(q,qn)&&loaded(qn,q)&&
                           uint64_t(s.addr)<uint64_t(q.addr)+q.size&&uint64_t(q.addr)<uint64_t(s.addr)+4)
                            return ImageResult::Section;
                    }
                }else if(!meta(name,s))return ImageResult::Section;
                continue;
            }
            if(s.size>UINT32_MAX-s.addr||(s.align>1&&s.addr%s.align))return ImageResult::Bounds;
            if(s.size>budget-info.loaded_bytes)return ImageResult::Limit;
            info.loaded_bytes+=s.size;
            if(s.addr<first)first=s.addr;
            if(s.addr+s.size>last)last=s.addr+s.size;
            for(unsigned j=1;j<i;++j){auto q=r.section(j);std::string_view qn;
                if(r.name(q,qn)&&loaded(qn,q)&&(name==qn||(s.addr<q.addr+q.size&&q.addr<s.addr+s.size)))return ImageResult::Section;}
            if(name==".text")text=contains(s,entry,1);
        }
    }
    if(!text||last<first||last-first>budget)return ImageResult::Limit;
    // Reject all undefined non-null symbols, even weak imports; no libc or IDF
    // symbols are needed because native code receives a checked C API table.
    for(unsigned i=1;i<shnum;++i){
        auto s=r.section(i);
        if(symbol_table(s)){
            auto table=r.section(s.link);
            if(s.entsize!=16||s.size<16||s.size%16||table.type!=3||!range(n,table.off,table.size))return ImageResult::Symbol;
            for(uint32_t j=0;j<s.size;j+=16){
                auto sym=p+s.off+j;uint16_t sh=u16(sym+14);std::string_view nm;
                if(!r.str(table,u32(sym),nm))return ImageResult::Symbol;
                if(!j){for(unsigned k=0;k<16;++k)if(sym[k])return ImageResult::Symbol;continue;}
                if(!sh)return ImageResult::Import;
                if(sh>=shnum&&sh!=0xfff1)return ImageResult::Symbol; // ABS permitted for metadata, not reloc targets
            }
        }
    }
    for(unsigned i=1;i<shnum;++i){
        auto s=r.section(i);if(s.type!=4)continue;
        auto syms=r.section(s.link);
        if(s.entsize!=12||s.size%12||!symbol_table(syms)||syms.entsize!=16||!range(n,syms.off,syms.size))return ImageResult::Relocation;
        if(s.size/12>1024-info.relocations)return ImageResult::Limit;
        info.relocations+=s.size/12;
        for(uint32_t j=0;j<s.size;j+=12){
            auto rel=p+s.off+j;uint32_t addr=u32(rel),v=u32(rel+4),type=v&255,index=v>>8;Section target{};
            if((addr&3)||!mapped(r,addr,4,&target)||index>=syms.size/16)return ImageResult::Relocation;
            if(type==2){if(index)return ImageResult::Relocation;continue;} // RTLD no-op
            if(type==5){ // Espressif loader reads the original word as the addend.
                if(index||target.type==8||!mapped(r,u32(p+target.off+(addr-target.addr)),1))return ImageResult::Relocation;
                continue;
            }
            if(type!=3&&type!=4)return ImageResult::Relocation;
            if(!index)return ImageResult::Relocation;
            auto sym=p+syms.off+index*16;auto sh=u16(sym+14);
            int64_t dest=int64_t(u32(sym+4))+int32_t(u32(rel+8));
            if(!sh||sh>=shnum||dest<0||dest>UINT32_MAX||!mapped(r,uint32_t(dest),1))return ImageResult::Relocation;
        }
    }
    out=info;return ImageResult::Ok;
}
}
