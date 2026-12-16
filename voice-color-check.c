#include "voice-color.c"

#define CHECK(condition) do { if (!(condition)) return __LINE__; } while (0)

static void test_push(RunVec *v,const TextRun *p){v->data[v->count++]=*p;}
static const Byte *mapped;
static unsigned hooked;
static Sprite seen;
static uintptr_t capture(void*scene,const Sprite *in){(void)scene; seen=*in;return 42;}

static int32_t test_hook(uintptr_t context, void *target, void *detour, void **original) {
    (void)context;
    const uint32_t expected[] = {LIVE_RVA, COLOR_RVA, ROW_RVA, SPRITE_A, SPRITE_B, MENTION_RVA, APPEND_RVA};
    if (hooked >= 7 || target != mapped + expected[hooked] || !detour || !original) return 1;
    hooked++;
    return 0;
}

static void test_log(uintptr_t context, uint32_t level, const char *message, size_t len) {
    (void)context;
    (void)level;
    (void)message;
    (void)len;
}

__declspec(dllexport) int voice_check(const wchar_t *path) {
    const SunbirdApi api = {1, 0, test_log, test_hook};
    CHECK(sunbird_native_init(&api) == 1 && hooked == 0);
    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                              NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    CHECK(file != INVALID_HANDLE_VALUE);
    HANDLE mapping = CreateFileMappingW(file, NULL, PAGE_READONLY | SEC_IMAGE_NO_EXECUTE, 0, 0, NULL);
    CHECK(mapping);
    mapped = MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0);
    CHECK(mapped);
    const int result = initialize(&api, mapped);
    UnmapViewOfFile(mapped);
    CloseHandle(mapping);
    CloseHandle(file);
    CHECK(result == 0 && hooked == 7);

    Byte source[96]={0},style[96]; CHECK(!mark_style(style,source,99));source[40]=2;CHECK(mark_style(style,source,99));CHECK(!tag_color(source));tag_put(99,11,123,0,0);CHECK(tag_color(style)==0x7bff);
    tag_put(99,11,0xff0000,256,0);TextRun items[8]={{.bytes=4}};memcpy(items[0].style,style,96);
    RunVec v={8,items,1};split_tag(&v,0,(const Byte*)"@a\xc3\xa9",4,test_push);
    CHECK(v.count==3&&items[2].bytes==2&&items[1].bytes==1);
    CHECK(tag_color(items[0].style)==0xff0000ff&&tag_color(items[2].style)==0xffff);
    CHECK(tag_color(items[1].style)==0x800080ff);style[40]=255;CHECK(!tag_color(style));style[40]=2;tag_put(99,12,456,0,0);CHECK(!tag_color(style));clear_tags();
    CHECK(brighter(0xff0000ff)==0xff3333ff && brighter(0x0064c8ff)==0x3383d3ff);
    Participant p={.rgba=0xff0000ff,.second=0x0000ffff};
    CHECK(gradient(&p,0)==p.rgba && gradient(&p,1024)==p.second);
    CHECK(gradient(&p,512)==0x800080ff);
    p.third=0x00ff00ff;
    CHECK(gradient(&p,512)==p.second && gradient(&p,1024)==p.third);
    cache[0]=p;
    Hsla tag=hsla(p.rgba);
    CHECK(!shade(NULL,0,0,10,&tag));
    tag=hsla(p.rgba-4);
    CHECK(shade(NULL,0,0,10,&tag)==p.rgba);
    CHECK(shade(NULL,10,0,10,&tag)!=p.rgba);
    CHECK(shade(NULL,20,0,10,&tag)!=p.rgba);
    tag=hsla(brighter(p.rgba-4));
    CHECK(shade(NULL,0,0,10,&tag)==brighter(p.rgba));
    CHECK(shade(NULL,10,0,10,&tag)==brighter(p.second));
    CHECK(shade(NULL,20,0,10,&tag)==brighter(p.third));
    Sprite test={.x=10,.y=120,.height=12,.color=hsla(p.rgba-4)};
    test.tail[23]=77;
    CHECK(submit(capture,(void*)&api,&test,0)==42 && !memcmp(&seen,&test,sizeof(test)));
    CHECK(submit(capture,(void*)&api,&test,1)==42 && seen.color.a==1 && seen.color.h==0);
    test.x+=20;CHECK(submit(capture,(void*)&api,&test,1)==42);
    test.y+=4;test.x+=20;
    CHECK(submit(capture,(void*)&api,&test,1)==42 && seen.color.h>.6f && seen.color.h<.7f);
    CHECK(test.color.a<1 && seen.tail[23]==77);
    test.color=hsla(0xabcdefFB);
    CHECK(submit(capture,(void*)&api,&test,1)==42 && !memcmp(&seen,&test,sizeof(test)));


    clear_colors();

    CHECK(record_participant(10, 20, 100) == 0);
    const Participant request = reserve_request(101);
    CHECK(request.guild == 10 && request.user == 20 && request.request > 0);
    CHECK(reserve_request(102).guild == 0);
    CHECK(!publish_color(11, 20, request.request, 0xf9d000, 0, 0, 103));
    CHECK(publish_color(10, 20, request.request, 0xf9d000, 0, 0, 103));
    CHECK(record_participant(10, 20, 104) == 0xf9d000ff);
    CHECK(record_participant(11, 20, 104) == 0);
    clear_colors();
    CHECK(!publish_color(10, 20, request.request, 0xffffff, 0, 0, 105));
    CHECK(record_participant(10, 20, 106) == 0);
    CHECK(reserve_request(107).request != request.request);
    return 0;
}

