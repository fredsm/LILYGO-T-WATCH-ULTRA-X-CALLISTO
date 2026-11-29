#include "image.h"
#include <cstdio>
#include <cstdlib>
#include <vector>
#include <fstream>
int main(int argc,char** argv){
    using namespace twatch::addons::native;
    if(argc<2||argc>3){std::fprintf(stderr,"Usage: native_image_check FILE [image-budget-kib]\n");return 2;}
    unsigned long kib=argc==3?std::strtoul(argv[2],nullptr,10):256;
    if(!kib||kib>256)return 2;
    std::ifstream in(argv[1],std::ios::binary|std::ios::ate);
    if(!in||in.tellg()<=0||in.tellg()>std::streamoff(max_image_bytes)){std::fprintf(stderr,"Invalid size or file\n");return 1;}
    std::vector<uint8_t> data(size_t(in.tellg()));in.seekg(0);
    if(!in.read(reinterpret_cast<char*>(data.data()),data.size()))return 1;
    ImageInfo info{};auto rc=validate(data.data(),data.size(),kib*1024,info);
    std::printf("%s: entry=%08x flags=%08x loaded=%u relocations=%u\n",message(rc),unsigned(info.entry),unsigned(info.flags),unsigned(info.loaded_bytes),unsigned(info.relocations));
    return rc==ImageResult::Ok?0:1;
}
