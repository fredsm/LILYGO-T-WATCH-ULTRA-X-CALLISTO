#include "map_vector_tile.h"
#include <cstring>
#include <cstdio>
namespace maps { namespace mvt {
namespace {
constexpr size_t max_bytes=512*1024;
constexpr unsigned max_layers=128,max_features=32768,max_commands=65536;
struct Reader{
    const uint8_t* p;size_t left;
    bool var(uint64_t& v){v=0;for(unsigned s=0;s<=63;s+=7){if(!left)return false;uint8_t b=*p++;--left;if(s==63&&(b&0xfe))return false;v|=uint64_t(b&127)<<s;if(!(b&128))return true;}return false;}
    bool take(size_t n,Span& out){if(n>left)return false;out={p,n};p+=n;left-=n;return true;}
    bool field(uint32_t& field,uint8_t& wire){uint64_t key;if(!var(key)||!key||key>>3>0x1fffffff)return false;field=uint32_t(key>>3);wire=uint8_t(key&7);return field!=0;}
    bool span(Span& out){uint64_t n;return var(n)&&n<=left&&take(size_t(n),out);}
    bool skip(uint8_t w){uint64_t v;Span s;switch(w){case 0:return var(v);case 1:return take(8,s);case 2:return span(s);case 5:return take(4,s);default:return false;}}
};
bool feature(Span data,Feature& f,uint32_t keys,uint32_t values){
    Reader r{data.data,data.size};bool seen_geometry=false,seen_tags=false,seen_type=false;
    while(r.left){uint32_t n;uint8_t w;uint64_t v;if(!r.field(n,w))return false;
        switch(n){
        case 1:if(w!=0||!r.var(f.id))return false;break;
        case 2:if(w!=2||seen_tags||!r.span(f.tags))return false;seen_tags=true;break;
        case 3:if(w!=0||seen_type||!r.var(v)||v>3)return false;f.type=Type(v);seen_type=true;break;
        case 4:if(w!=2||seen_geometry||!r.span(f.geometry))return false;seen_geometry=true;break;
        default:if(!r.skip(w))return false;
        }
    }
    Reader tags{f.tags.data,f.tags.size};while(tags.left){uint64_t k,v;if(!tags.var(k)||!tags.var(v)||k>=keys||v>=values)return false;}
    return seen_geometry&&seen_type&&f.type!=Type::Unknown&&geometry(f,nullptr,nullptr);
}
bool geom_pass(const Feature& f,GeometryVisitor visitor,void* context){
    if(!f.geometry.data||!f.geometry.size||f.geometry.size>max_bytes)return false;
    Reader r{f.geometry.data,f.geometry.size};int64_t x=0,y=0;unsigned total=0,segments=0;bool open=false;
    while(r.left){uint64_t cmd;if(!r.var(cmd)||cmd>UINT32_MAX)return false;
        unsigned op=unsigned(cmd&7),count=unsigned(cmd>>3);
        if(!count||count>max_commands-total)return false;total+=count;
        if(op==1){
            if(f.type!=Type::Point&&count!=1)return false;
            if(f.type==Type::Polygon&&open)return false;
            if(f.type==Type::Line&&open&&!segments)return false;
            open=true;segments=0;
        }else if(op==2){
            if(!open||f.type==Type::Point)return false;segments+=count;
        }else if(op==7){
            if(f.type!=Type::Polygon||!open||segments<2||count!=1)return false;
            if(visitor&&!visitor(Command::Close,int32_t(x),int32_t(y),context))return false;
            open=false;continue;
        }else return false;
        for(unsigned i=0;i<count;++i){
            uint64_t a,b;if(!r.var(a)||!r.var(b)||a>UINT32_MAX||b>UINT32_MAX)return false;
            auto zig=[](uint64_t v){return int64_t(v>>1)-int64_t(v&1)*int64_t((v>>1)*2+1);};
            x+=zig(a);y+=zig(b);
            // Permit buffered geometry but reject unreasonable coordinates.
            constexpr int64_t limit=1LL<<24;
            if(x < -limit||x>limit||y < -limit||y>limit)return false;
            if(visitor&&!visitor(Command(op),int32_t(x),int32_t(y),context))return false;
        }
    }
    if(!total)return false;
    if(f.type==Type::Polygon)return !open;
    if(f.type==Type::Line)return open&&segments>0;
    return f.type==Type::Point&&open;
}
bool layer(Span data,FeatureVisitor visitor,void* context,unsigned& budget,AttributeIndex* index){
    if(index)index->road_class=index->highway=index->name=index->english=index->english_alt=UINT32_MAX;
    Reader r{data.data,data.size};Layer l;l.fields=data;uint32_t keys=0,values=0;bool name=false,version=false,extent=false;
    l.index=index;
    while(r.left){
        const size_t offset=data.size-r.left;
        uint32_t n;uint8_t w;uint64_t v;Span s;if(!r.field(n,w))return false;
        if(n==1){if(w!=2||name||!r.span(l.name)||!l.name.size||l.name.size>256)return false;name=true;}
        else if(n==3||n==4){
            if(w!=2||!r.span(s))return false;
            if(n==3){
                if(index){
                    auto remember=[&](const char* text,uint32_t& id){
                        if(id==UINT32_MAX && s.size==std::strlen(text) && !std::memcmp(s.data,text,s.size))id=keys;
                    };
                    remember("class",index->road_class);remember("highway",index->highway);
                    remember("name",index->name);remember("name:en",index->english);remember("name_en",index->english_alt);
                }
                ++keys;
            }else{
                if(index && values%AttributeIndex::stride==0 && values/AttributeIndex::stride<AttributeIndex::blocks)
                    index->offsets[values/AttributeIndex::stride]=uint32_t(offset);
                ++values;
            }
        }
        else if(n==5){if(w!=0||extent||!r.var(v)||!v||v>65536)return false;l.extent=uint32_t(v);extent=true;}
        else if(n==15){if(w!=0||version||!r.var(v)||(v!=1&&v!=2))return false;l.version=uint32_t(v);version=true;}
        else if(!r.skip(w))return false;
    }
    if(!name||!version)return false;
    if(index)index->count=values;
    r={data.data,data.size};
    while(r.left){uint32_t n;uint8_t w;Span s;if(!r.field(n,w))return false;
        if(n==2){if(w!=2||!r.span(s)||!budget)return false;--budget;Feature f;if(!feature(s,f,keys,values))return false;if(visitor&&!visitor(l,f,context))return false;}
        else if(!r.skip(w))return false;
    }
    return true;
}
}
bool geometry(const Feature& f,GeometryVisitor visitor,void* context){
    if(!geom_pass(f,nullptr,nullptr))return false;return !visitor||geom_pass(f,visitor,context);
}
bool draw_validated(const Feature& f,GeometryVisitor visitor,void* context){
    return geom_pass(f,visitor,context);
}
static Span attribute_value(const Layer& l,const Feature& f,const char* key){
    if(!key||!l.fields.data||!f.tags.data||f.tags.size>512)return {};
    const size_t len=std::strlen(key);Reader r{l.fields.data,l.fields.size};
    uint32_t index=0,target=UINT32_MAX;unsigned fields=0;
    if(l.index){
        bool known=true;
        if(!std::strcmp(key,"class"))target=l.index->road_class;
        else if(!std::strcmp(key,"highway"))target=l.index->highway;
        else if(!std::strcmp(key,"name"))target=l.index->name;
        else if(!std::strcmp(key,"name:en"))target=l.index->english;
        else if(!std::strcmp(key,"name_en"))target=l.index->english_alt;
        else known=false;
        if(known)r.left=0;
    }
    while(r.left&&++fields<=8192){uint32_t n;uint8_t w;Span s;if(!r.field(n,w))return {};
        if(n==3){if(w!=2||!r.span(s))return {};if(s.size==len&&!std::memcmp(s.data,key,len)){target=index;break;}++index;}
        else if(!r.skip(w))return {};
    }
    if(target==UINT32_MAX)return {};
    Reader tags{f.tags.data,f.tags.size};uint64_t value=UINT64_MAX;
    while(tags.left){uint64_t k,v;if(!tags.var(k)||!tags.var(v))return {};if(k==target){value=v;break;}}
    if(value==UINT64_MAX || (l.index && value>=l.index->count))return {};
    r={l.fields.data,l.fields.size};index=0;fields=0;
    if(l.index && value/AttributeIndex::stride<AttributeIndex::blocks){
        // Tag bounds were checked against the layer's value count by feature().
        const unsigned block=unsigned(value/AttributeIndex::stride);
        const auto offset=l.index->offsets[block];
        if(offset>=l.fields.size)return {};
        r={l.fields.data+offset,l.fields.size-offset};index=block*AttributeIndex::stride;
    }
    while(r.left&&++fields<=8192){uint32_t n;uint8_t w;Span s;if(!r.field(n,w))return {};
        if(n==4){if(w!=2||!r.span(s))return {};if(index++==value){
            return s;
        }}else if(!r.skip(w))return {};
    }
    return {};
}
Span attribute(const Layer& l,const Feature& f,const char* key){
    Span s=attribute_value(l,f,key);Reader v{s.data,s.size};uint32_t n;uint8_t w;
    while(v.left){if(!v.field(n,w))return {};if(n==1){if(w!=2||!v.span(s))return {};return s;}if(!v.skip(w))return {};}
    return {};
}
bool attribute_text(const Layer& l,const Feature& f,const char* key,char* out,size_t cap){
    if(!out||cap<2)return false;out[0]=0;Span s=attribute_value(l,f,key);Reader v{s.data,s.size};uint32_t n;uint8_t w;
    while(v.left){if(!v.field(n,w))return false;if(n==1&&w==2){if(!v.span(s))return false;size_t len=s.size<cap-1?s.size:cap-1;
        if(len<s.size)while(len&&((s.data[len]&0xc0)==0x80))--len;
        size_t j=0;for(size_t i=0;i<len;++i){uint8_t c=s.data[i];if(c<32||c==127)c=' ';if(c==' '&&(!j||out[j-1]==' '))continue;out[j++]=char(c);}while(j&&out[j-1]==' ')--j;out[j]=0;return j!=0;}
        if(n>=4&&n<=6&&w==0){uint64_t raw;if(!v.var(raw))return false;int len=0;if(n==5)len=std::snprintf(out,cap,"%llu",(unsigned long long)raw);else{int64_t num=0;if(n==6)num=int64_t(raw>>1)^-int64_t(raw&1);else std::memcpy(&num,&raw,sizeof(num));len=std::snprintf(out,cap,"%lld",(long long)num);}if(len<1||size_t(len)>=cap){out[0]=0;return false;}return true;}
        if(!v.skip(w))return false;
    }return false;
}
bool visit(Span tile,FeatureVisitor visitor,void* context,AttributeIndex* index){
    if(!tile.data||!tile.size||tile.size>max_bytes)return false;
    Reader r{tile.data,tile.size};unsigned layers=0,budget=max_features;
    while(r.left){uint32_t n;uint8_t w;Span s;if(!r.field(n,w))return false;
        if(n==3){if(w!=2||!r.span(s)||++layers>max_layers||!layer(s,visitor,context,budget,index))return false;}
        else if(!r.skip(w))return false;
    }
    return layers>0;
}
}}
