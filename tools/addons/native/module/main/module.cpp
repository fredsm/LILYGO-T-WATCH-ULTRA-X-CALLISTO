extern "C" int twatch_fixture_entry(int argc,char** argv);
// project_elf compiles main as app_main and sets the ELF entry to app_main.
// This artifact is never flashed as a normal firmware.
extern "C" int app_main(int argc,char** argv){return twatch_fixture_entry(argc,argv);}
