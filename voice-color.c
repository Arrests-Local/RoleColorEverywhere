#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdatomic.h>
#include <string.h>

typedef uint8_t Byte;
typedef void (*Reply)(void *, const Byte *, size_t);

typedef struct {
    uint32_t version;
    uintptr_t context;
    void (*log)(uintptr_t, uint32_t, const char *, size_t);
    int32_t (*hook)(uintptr_t, void *, void *, void **);
} SunbirdApi;

typedef void *(*VoiceRow)(void *, uintptr_t, uintptr_t, uint64_t, const Byte *,
                          uintptr_t, uintptr_t, uintptr_t, uintptr_t);

typedef struct {
    const Byte *use_solid;
    const uint32_t *rgba;
    void *theme;
    void *styled_name;
    void *name_context;
} NameColorArgs;
typedef void *(*NameColor)(void *, void *, const NameColorArgs *);

enum {
    CACHE_CAPACITY = 128,
    VISIBLE_MS = 15000,
    COLOR_TTL_MS = 60000,
    MISS_TTL_MS = 15000,
    REQUEST_TTL_MS = 10000,
    ROW_RVA = 0x0543b515,
    COLOR_RVA = 0x0512b016,
    SIDEBAR_ROW_CALL = 0x05363262,
    NAME_COLOR_CALL = 0x0543cb50
};

typedef struct {
    uint64_t guild, user, last_seen, expires, request;
    uint32_t rgba, second, third;
} Participant;

static Participant cache[CACHE_CAPACITY];
static uint64_t next_request;
static SRWLOCK cache_lock = SRWLOCK_INIT;
static DWORD row_color_slot = TLS_OUT_OF_INDEXES;
static uintptr_t sidebar_return, color_return;
static _Atomic(void *) row_original, color_original;

static uint32_t gradient(const Participant *p,unsigned pos){
    if(!p->second || !p->rgba) return p->rgba;
    if(pos>=1024) return p->third?p->third:p->second;
    uint32_t stops[]={p->rgba,p->second,p->third};
    unsigned phase=pos*(p->third?2:1), i=phase/1024,t=phase%1024;
    t=t*t*(3072-2*t)>>20;
    uint32_t result=255;
    for(unsigned s=8;s<=24;s+=8) {
        unsigned a=(stops[i]>>s)&255, b=(stops[i+1]>>s)&255;
        result|=((a*(1024-t)+b*t+512)>>10)<<s;
    }
    return result;
}

static uint32_t record_participant(uint64_t guild, uint64_t user, uint64_t now) {
    uint32_t rgba = 0;
    AcquireSRWLockExclusive(&cache_lock);
    Participant *oldest = &cache[0];
    for (size_t i = 0; i < CACHE_CAPACITY; i++) {
        Participant *entry = &cache[i];
        if (entry->guild == guild && entry->user == user) {
            entry->last_seen = now;
            rgba = entry->second && entry->rgba ? entry->rgba-4 : entry->rgba;
            goto done;
        }
        if (entry->last_seen < oldest->last_seen) oldest = entry;
    }
    *oldest = (Participant){.guild = guild, .user = user, .last_seen = now};
done:
    ReleaseSRWLockExclusive(&cache_lock);
    return rgba;
}

static Participant reserve_request(uint64_t now) {
    Participant request = {0};
    AcquireSRWLockExclusive(&cache_lock);
    for (size_t i = 0; i < CACHE_CAPACITY; i++) {
        Participant *entry = &cache[i];
        if (!entry->guild || now - entry->last_seen >= VISIBLE_MS || now < entry->expires) continue;

        entry->request = ++next_request;
        entry->expires = now + REQUEST_TTL_MS;
        request = *entry;
        break;
    }
    ReleaseSRWLockExclusive(&cache_lock);
    return request;
}

static bool publish_color(uint64_t guild, uint64_t user, uint64_t request, uint32_t rgb, uint32_t second, uint32_t third, uint64_t now) {
    bool accepted = false;
    AcquireSRWLockExclusive(&cache_lock);
    for (size_t i = 0; i < CACHE_CAPACITY; i++) {
        Participant *entry = &cache[i];
        if (entry->guild != guild || entry->user != user || entry->request != request) continue;
        entry->second = second ? ((second-1)<<8)|255 : 0;
        entry->third = third ? ((third-1)<<8)|255 : 0;
        entry->rgba = rgb ? (rgb << 8) | 0xff : 0;
        entry->expires = now + (rgb ? COLOR_TTL_MS : MISS_TTL_MS);
        entry->request = 0;
        accepted = true;
        break;
    }
    ReleaseSRWLockExclusive(&cache_lock);
    return accepted;
}

static void reset_runs(void);
static void clear_colors(void) {
    AcquireSRWLockExclusive(&cache_lock);
    reset_runs();
    memset(cache, 0, sizeof(cache));
    ReleaseSRWLockExclusive(&cache_lock);
}

static void *voice_row(void *out, uintptr_t row, uintptr_t guild_tag, uint64_t guild,
                       const Byte *participant, uintptr_t state, uintptr_t kind,
                       uintptr_t window, uintptr_t context) {
    VoiceRow original = (VoiceRow)atomic_load_explicit(&row_original, memory_order_acquire);
    uint32_t rgba = 0;
    if ((uintptr_t)__builtin_return_address(0) == sidebar_return &&
        (Byte)guild_tag == 1 && guild && participant) {
        // Phoenix copies this field into the voice-user-name element's participant key.
        uint64_t user;
        memcpy(&user, participant + 0x48, sizeof(user));
        if (user) rgba = record_participant(guild, user, GetTickCount64());
    }

    void *previous = TlsGetValue(row_color_slot);
    if (!TlsSetValue(row_color_slot, (void *)(uintptr_t)rgba)) {
        return original(out, row, guild_tag, guild, participant, state, kind, window, context);
    }
    void *result = original(out, row, guild_tag, guild, participant, state, kind, window, context);
    TlsSetValue(row_color_slot, previous);
    return result;
}

enum { LIVE_RVA=0x508b49b, LIVE_CALL=0x543ccc1 };
static uintptr_t live_return;
static _Atomic(void *) live_original;
typedef void *(*LiveStyle)(void *,void *,void *,void *,const Byte *);

// Lift each RGB channel one fifth of its remaining headroom, preserving alpha.
static uint32_t brighter(uint32_t color) {
    if ((color&255)==251) return color+1;
    uint32_t result=color & 255;
    for (unsigned shift=8;shift<=24;shift+=8) {
        unsigned c=(color>>shift)&255;
        result |= (c+(257-c)/5)<<shift;
    }
    return result;
}

// The row passes a separate 88-byte style capture to the reactive label.
// Forward a copy with only its final color field changed.
int _fltused=0;
enum {SPRITE_A=0x9a70f40, SPRITE_B=0x9a715d0, CALL_A=0x9bbbee3, CALL_B=0x9bbbf9e};
typedef struct {float h,s,l,a;} Hsla;
static float mag(float n){return n<0?-n:n;}
static Hsla hsla(uint32_t rgb){
    float r=(rgb>>24)/255.f,g=((rgb>>16)&255)/255.f,b=((rgb>>8)&255)/255.f;
    float hi=r>g?r:g,lo=r<g?r:g;
    if(b>hi) hi=b;
    if(b<lo) lo=b;
    float d=hi-lo,l=(hi+lo)*.5f,h=0,s=0;
    if(d>0){
        h=(hi==r?(g-b)/d:hi==g?2+(b-r)/d:4+(r-g)/d)/6;
        if(h<0) h+=1;
        s=d/(1-mag(2*l-1));
    }
    return (Hsla){h,s,l,(rgb&255)/255.f};
}
typedef struct {uint64_t id,guild; uint32_t rgb;Participant palette;} Mention;
static Mention tags[256];
static unsigned next_tag;
static SRWLOCK tag_lock=SRWLOCK_INIT;
static void clear_tags(void) {
    AcquireSRWLockExclusive(&tag_lock);
    memset(tags,0,sizeof(tags)); next_tag=0;
    ReleaseSRWLockExclusive(&tag_lock);
}
static _Atomic unsigned used_tags; static void tag_put(uint64_t id,uint64_t guild,uint32_t rgb,uint32_t second,uint32_t third) {
    Participant palette={.rgba=(rgb<<8)|255,.second=second?((second-1)<<8)|255:0,.third=third?((third-1)<<8)|255:0};
    if(rgb)used_tags++;
    AcquireSRWLockExclusive(&tag_lock);
    for(unsigned i=0;i<256;i++) if(tags[i].id==id){
        tags[i].palette=palette;tags[i].rgb=tags[i].guild==guild?rgb:0;
        if(tags[i].guild!=guild)tags[i].guild=0;
        ReleaseSRWLockExclusive(&tag_lock);return;
    }
    tags[next_tag++%256]=(Mention){id,guild,rgb,palette};
    ReleaseSRWLockExclusive(&tag_lock);
}


static _Atomic unsigned tag_glyphs;
// Track the span of each painted row. Use five em until the second paint.
typedef struct {void *window; float y,start,last,size,span; uint32_t rgb;} Run;
static Run runs[128];
static unsigned cursor;
static void reset_runs(void){memset(runs,0,sizeof(runs));}
static uint32_t shade(void *window,float x,float y,float size,const Hsla *color){
    if(!color || !(size>0 && size<256)) return 0;
    int speaking=mag(color->a-252.f/255)<.00001f;
    if(!speaking && !(mag(color->a-251.f/255)<.00001f)) return 0;
    if(!TryAcquireSRWLockExclusive(&cache_lock)) return 0;
    uint32_t result=0;
    for(unsigned i=0;i<CACHE_CAPACITY;i++){
        const Participant *p=&cache[i];
        if(!p->second || !p->rgba) continue;
        Hsla base=hsla(p->rgba);
        if(!(mag(base.h-color->h)<.0001f && mag(base.s-color->s)<.0001f &&
             mag(base.l-color->l)<.0001f)) continue;
        Run *run=NULL;
        for(unsigned j=0;j<128;j++){
            Run *r=&runs[j];
            if(r->window==window && mag(r->y-y)<size*.8f && r->size==size && r->rgb==p->rgba){run=r;break;}
        }
        if(!run || x<run->start || x>run->last+size*2){
            run=run?run:&runs[cursor++%128];
            *run=(Run){window,y,x,x,size,size*5,p->rgba};
        }else if(x<=run->last){
            float width=run->last-run->start;
            if(width>size*.25f) run->span=width;
            run->start=x;
        }
        run->last=x;
        float f=(x-run->start)/run->span;
        result=gradient(p,f>=1?1024:f>0?(unsigned)(f*1024):0);
        if(speaking) result=brighter(result);
        break;
    }
    ReleaseSRWLockExclusive(&cache_lock);
    return result;
}
// Phoenix 2.0.101321 copies 112 bytes from each monochrome sprite.
// Filter by caller before reading the sprite. Leave Sunbird's glyph hook alone.
typedef struct {
    Byte head[40];
    float x,y,width,height,clip[4];
    Hsla color;
    Byte tail[24];
} Sprite;
_Static_assert(sizeof(Sprite)==112 && offsetof(Sprite,color)==72,"sprite layout");
typedef uintptr_t (*Submit)(void*,const Sprite*);
static _Atomic(void*) sprite_a, sprite_b;
static uintptr_t return_a,return_b;
static uintptr_t submit(Submit original,void *scene,const Sprite *in, int glyph){
    if(!glyph || !in) return original(scene,in);
    // Ink boxes vary with ascenders and descenders. Group by vertical center.
    float center=in->y+in->height*.5f;
    uint32_t rgb=shade(scene,in->x,center,16.f,&in->color);
    if(!rgb) return original(scene,in);
    _Alignas(16) Sprite copy;
    memcpy(&copy,in,sizeof(copy));
    copy.color=hsla(rgb);
    return original(scene,&copy);
}
#define SPRITE_HOOK(id) \
static uintptr_t draw_##id(void *scene,const Sprite *in){ \
    Submit original=(Submit)atomic_load_explicit(&sprite_##id,memory_order_acquire); \
    return submit(original,scene,in,(uintptr_t)__builtin_return_address(0)==return_##id); \
}
SPRITE_HOOK(a)
SPRITE_HOOK(b)
static const Byte sprite_entry[]="\x55\x41\x57\x41\x56\x41\x54\x56\x57\x53\x48\x81\xec\x40\x02\x00\x00\x48\x8d\xac\x24\x80\x00\x00\x00";


static void *live_style(void *out,void *a,void *b,void *c,const Byte *capture) {
    LiveStyle original=(LiveStyle)atomic_load_explicit(&live_original,memory_order_acquire);
    if ((uintptr_t)__builtin_return_address(0)!=live_return) return original(out,a,b,c,capture);
    uint32_t rgba=(uint32_t)(uintptr_t)TlsGetValue(row_color_slot);
    if (!rgba) return original(out,a,b,c,capture);
    _Alignas(16) Byte copy[0x58];
    memcpy(copy,capture,sizeof(copy));
    uint32_t tint=brighter(rgba);
    memcpy(copy+0x50,&tint,sizeof(tint));
    return original(out,a,b,c,copy);
}

static void *voice_name_color(void *out, void *element, const NameColorArgs *args) {
    NameColor original = (NameColor)atomic_load_explicit(&color_original, memory_order_acquire);
    if ((uintptr_t)__builtin_return_address(0) != color_return) return original(out, element, args);

    const uint32_t rgba = (uint32_t)(uintptr_t)TlsGetValue(row_color_slot);
    if (!rgba) return original(out, element, args);

    // Use the native solid-color branch. Its call consumes the arguments synchronously.
    const Byte use_solid = 1;
    NameColorArgs override = *args;
    override.use_solid = &use_solid;
    const uint32_t tint = *args->use_solid ? brighter(rgba) : rgba;
    override.rgba = &tint;
    return original(out, element, &override);
}

static bool supported_image(const Byte *image) {
    const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)image;
    if (!image || dos->e_magic != IMAGE_DOS_SIGNATURE ||
        dos->e_lfanew < (LONG)sizeof(*dos) || dos->e_lfanew > 4096) return false;
    const IMAGE_NT_HEADERS64 *pe = (const IMAGE_NT_HEADERS64 *)(image + dos->e_lfanew);
    return pe->Signature == IMAGE_NT_SIGNATURE &&
           pe->FileHeader.Machine == IMAGE_FILE_MACHINE_AMD64 &&
           pe->OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC &&
           pe->FileHeader.TimeDateStamp == 0x8ba1fa0c &&
           pe->OptionalHeader.SizeOfImage == 0x1df38000 &&
           pe->OptionalHeader.CheckSum == 0x1df2e928;
}

enum { MENTION_RVA=0xf62113b };
static const Byte mention_entry[]="\x41\x57\x41\x56\x56\x57\x53\x48\x83\xec\x50\x48\x89\xd7\x48\x89\xce\x4c\x8b\xbc\x24\xa0\x00\x00\x00\x41\x80\x7f\x56\x00";
typedef void *(*Foreground)(void *,void *,void *,void *,const Byte *);
static _Atomic(void*) foreground_original;
enum { APPEND_RVA=0x8214667, USER_SITE=0xf73d42a, ROLE_SITE=0xf73d6cc };
static const Byte append_entry[]="\x55\x41\x56\x56\x57\x53\x48\x81\xec\x80\x00\x00\x00\x48\x8d\xac\x24\x80\x00\x00\x00";
static _Atomic(void*) append_original;
static uintptr_t user_site,role_site;
typedef uintptr_t (*Append)(void*,const Byte*,size_t,const Byte*,const uint64_t*);
static _Atomic unsigned links,marked,painted,matched,updates;
static const uint32_t marker=0x52434532;
static bool mark_style(Byte *out,const Byte *style,uint64_t id){
    uint32_t kind;
    memcpy(&kind,style+0x28,4);
    if(kind!=2||!id)return false;
    // Variant 2 has no role payload. Phoenix copies 96 bytes into each run.
    memcpy(out,style,96);
    memcpy(out+0x2c,&marker,4);
    memcpy(out+0x30,&id,8);memset(out+56,0,4);
    return true;
}
typedef struct {size_t bytes;Byte style[96];} TextRun;
typedef struct {size_t cap;TextRun *data;size_t count;} RunVec;
_Static_assert(sizeof(TextRun)==104,"layout");
typedef void (*PushRun)(RunVec*,const TextRun*);
static PushRun push_run;
static const Byte push_entry[]="\x41\x56\x56\x57\x53\x48\x83\xec\x28\x48\x89\xd6\x48\x89\xcb\x4c\x8b\x71\x10";
static void split_tag(RunVec *v,size_t before,const Byte *text,size_t len,PushRun push){
    if(len<2||len>256||v->count!=before+1||v->count>v->cap||!v->data)return;
    TextRun part=v->data[before];
    uint32_t stamp;
    memcpy(&stamp,part.style+44,4);
    if(part.bytes!=len||stamp!=marker||text[0]!='@')return;
    unsigned starts[66],n=0;
    for(unsigned i=0;i<len;i++){
        if((text[i]&192)==128)continue;
        if(n>=64)return;
        starts[n++]=i;
    }
    if(n<2)return;
    starts[n]=(unsigned)len;
    // Preserve the text, action range and total byte length. Only subdivide its style.
    for(unsigned i=0;i<n;i++){
        part.bytes=starts[i+1]-starts[i];
        uint32_t pos=i*1024/(n-1);
        memcpy(part.style+56,&pos,4);
        if(i==0)v->data[before]=part;
        else push(v,&part);
    }
}

static uintptr_t append_link(void *builder,const Byte *text,size_t len,const Byte *style,const uint64_t *link){
    Append fn=(Append)atomic_load_explicit(&append_original,memory_order_acquire);
    uintptr_t site=(uintptr_t)__builtin_return_address(0);
    _Alignas(16) Byte copy[96];
    if(style&&link&&text&&len&&text[0]=='@'){
        links++;
        uint64_t id=0;
        if(site==user_site && link[0]==6)id=link[1];
        if(site==role_site && link[0]==7 && link[1]==1)id=link[2];
        if(mark_style(copy,style,id)){marked++;style=copy;}
    }
    if(style!=copy||len>256)return fn(builder,text,len,style,link);
    Byte saved[256];memcpy(saved,text,len);
    RunVec *runs=(RunVec*)((Byte*)builder+24);
    size_t before=runs->count;
    uintptr_t result=fn(builder,text,len,style,link);
    split_tag(runs,before,saved,len,push_run);
    return result;
}
static uint32_t tag_color(const Byte *style){
    uint32_t kind,stamp;uint64_t id;
    memcpy(&kind,style+40,4);
    if(kind!=2)return 0;
    memcpy(&stamp,style+44,4);
    if(stamp!=marker)return 0;
    painted++;
    memcpy(&id,style+48,8);
    uint32_t rgb=0;
    AcquireSRWLockShared(&tag_lock);
    for(unsigned i=0;i<256;i++)if(tags[i].id==id){uint32_t pos;memcpy(&pos,style+56,4);
        if(tags[i].rgb){
            rgb=gradient(&tags[i].palette,pos);
            if(pos&&tags[i].palette.second)tag_glyphs++;
        }break;}
    ReleaseSRWLockShared(&tag_lock);
    if(rgb)matched++;
    return rgb;
}

static void *foreground(void *out,void *theme,void *options,void *normal,const Byte *style) {
    Foreground fn=(Foreground)atomic_load_explicit(&foreground_original,memory_order_acquire);
    void *result=fn(out,theme,options,normal,style);
    if(result==out && out && style){
        uint32_t rgb=tag_color(style);
        if(rgb && !style[0x56] && !style[0x53] && !style[0x54] && !style[0x52] && !style[0x4a] && options && !((Byte*)options)[8]){ updates++; Hsla color=hsla(rgb); memcpy(out,&color,sizeof(color)); }
    }
    return result;
}

static int initialize(const SunbirdApi *api, const Byte *image) {
    if (!api || api->version != 1) return 1;
    if (!supported_image(image)) {
        static const char message[] = "RoleColorEverywhere requires Phoenix 2.0.101321 on Windows x64.";
        api->log(api->context, 0, message, sizeof(message) - 1);
        return 1;
    }

    static const Byte row_entry[] =
        "\x55\x41\x57\x41\x56\x41\x55\x41\x54\x56\x57\x53\x48\x81\xec\x48\x0e\x00\x00\x48\x8d\xac\x24\x80";
    static const Byte color_entry[] =
        "\x41\x56\x56\x57\x53\x48\x81\xec\xb8\x00\x00\x00\x4c\x89\xc7\x48\x89\xce\x49\x8b\x00\x80\x38\x00";
    static const Byte row_call[] = "\xe8\xae\x82\x0d\x00";
    static const Byte color_call[] = "\xe8\xc1\xe4\xce\xff";
    if (row_color_slot == TLS_OUT_OF_INDEXES ||
        memcmp(image+0x8217076,push_entry,sizeof(push_entry)-1) ||
        memcmp(image+APPEND_RVA,append_entry,sizeof(append_entry)-1) ||
        memcmp(image + MENTION_RVA,mention_entry,sizeof(mention_entry)-1) ||
        memcmp(image + LIVE_RVA, "\x55\x41\x56\x56\x57\x53\x48\x81\xec\x00\x02\x00\x00\x48\x8d\xac\x24\x80\x00\x00\x00",21) ||
        memcmp(image + LIVE_CALL, "\xe8\xd5\xe7\xc4\xff",5) ||
        memcmp(image + SPRITE_A,sprite_entry,sizeof(sprite_entry)-1) ||
        memcmp(image + SPRITE_B,sprite_entry,sizeof(sprite_entry)-1) ||
        memcmp(image + CALL_A,"\xe8\x58\x50\xeb\xff",5) ||
        memcmp(image + CALL_B,"\xe8\x2d\x56\xeb\xff",5) ||
        memcmp(image + ROW_RVA, row_entry, sizeof(row_entry) - 1) ||
        memcmp(image + COLOR_RVA, color_entry, sizeof(color_entry) - 1) ||
        memcmp(image + SIDEBAR_ROW_CALL, row_call, sizeof(row_call) - 1) ||
        memcmp(image + NAME_COLOR_CALL, color_call, sizeof(color_call) - 1)) {
        static const char message[] = "The Phoenix voice name renderer did not match the preview.";
        api->log(api->context, 0, message, sizeof(message) - 1);
        return 1;
    }

    push_run=(PushRun)(image+0x8217076);
    user_site=(uintptr_t)image+USER_SITE+5; role_site=(uintptr_t)image+ROLE_SITE+5;
    sidebar_return = (uintptr_t)image + SIDEBAR_ROW_CALL + 5;
    color_return = (uintptr_t)image + NAME_COLOR_CALL + 5;
        live_return = (uintptr_t)image + LIVE_CALL + 5;
    return_a=(uintptr_t)(image+CALL_A+5);
    return_b=(uintptr_t)(image+CALL_B+5);
    if (api->hook(api->context, (void *)(image + LIVE_RVA), (void *)live_style, (void **)&live_original) ||
        api->hook(api->context, (void *)(image + COLOR_RVA), (void *)voice_name_color,
                  (void **)&color_original) ||
        api->hook(api->context, (void *)(image + ROW_RVA), (void *)voice_row,
                  (void **)&row_original) ||
        api->hook(api->context,(void*)(image+SPRITE_A),(void*)draw_a,(void**)&sprite_a) ||
        api->hook(api->context,(void*)(image+SPRITE_B),(void*)draw_b,(void**)&sprite_b) ||
        api->hook(api->context,(void*)(image+MENTION_RVA),(void*)foreground,(void**)&foreground_original) ||
        api->hook(api->context,(void*)(image+APPEND_RVA),(void*)append_link,(void**)&append_original)) {
        static const char message[] = "Could not attach the voice color preview.";
        api->log(api->context, 0, message, sizeof(message) - 1);
        return 1;
    }
    return 0;
}

static size_t append_number(Byte *output, uint64_t value) {
    Byte digits[20];
    size_t count = 0;
    do {
        digits[count++] = '0' + value % 10;
        value /= 10;
    } while (value);
    for (size_t i = 0; i < count; i++) output[i] = digits[count - i - 1];
    return count;
}

static bool read_number(const Byte **input, const Byte *end, uint64_t *value) {
    const Byte *cursor = *input;
    if (cursor == end || *cursor < '0' || *cursor > '9') return false;
    *value = 0;
    while (cursor != end && *cursor >= '0' && *cursor <= '9') {
        const uint64_t digit = *cursor++ - '0';
        if (*value > (UINT64_MAX - digit) / 10) return false;
        *value = *value * 10 + digit;
    }
    *input = cursor;
    return true;
}

__declspec(dllexport) void mention_stats(const Byte *arg,size_t length,Reply reply,void *slot){
    (void)arg;(void)length;
    Byte out[96]; size_t n=0;
    unsigned data[]={links,marked,painted,matched,updates,used_tags,tag_glyphs};
    for(unsigned i=0;i<7;i++){n+=append_number(out+n,data[i]);out[n++]=58;}
    reply(slot,out,n-1);
}
__declspec(dllexport) void mention_set(const Byte *arg,size_t length,Reply reply,void *slot){
    if(!length){clear_tags();reply(slot,(const Byte*)"1",1);return;}
    const Byte *end=arg+length;
    uint64_t id,guild,rgb,second,third;
    bool ok=read_number(&arg,end,&id)&&id&&arg<end&&*arg++==':'&&
        read_number(&arg,end,&guild)&&guild&&arg<end&&*arg++==':'&&
        read_number(&arg,end,&rgb)&&rgb<=0xffffff&&arg<end&&*arg++==':'&&
        read_number(&arg,end,&second)&&second<=0x1000000&&arg<end&&*arg++==':'&&
        read_number(&arg,end,&third)&&third<=0x1000000&&arg==end;
    if(ok)tag_put(id,guild,(uint32_t)rgb,(uint32_t)second,(uint32_t)third);
    reply(slot,(const Byte*)(ok?"1":"0"),1);
}

__declspec(dllexport) void role_next(const Byte *arg, size_t length, Reply reply, void *slot) {
    (void)arg;
    (void)length;
    const Participant request = reserve_request(GetTickCount64());
    Byte output[62];
    size_t used = 0;
    if (request.guild) {
        used += append_number(output + used, request.guild);
        output[used++] = ':';
        used += append_number(output + used, request.user);
        output[used++] = ':';
        used += append_number(output + used, request.request);
    }
    reply(slot, output, used);
}

__declspec(dllexport) void role_set(const Byte *arg, size_t length, Reply reply, void *slot) {
    uint64_t parts[6];
    bool accepted = false;
    if (arg && length <= 96) {
        const Byte *end = arg + length;
        for (size_t i = 0; i < 6; i++) {
            if (!read_number(&arg, end, &parts[i])) goto done;
            if (i < 5 && (arg == end || *arg++ != ':')) goto done;
        }
        if (arg == end && parts[0] && parts[1] && parts[2] && parts[3] <= 0xffffff && parts[4] <= 0x1000000 && parts[5] <= 0x1000000) {
            accepted = publish_color(parts[0], parts[1], parts[2], (uint32_t)parts[3], (uint32_t)parts[4], (uint32_t)parts[5], GetTickCount64());
        }
    }
done:
    reply(slot, (const Byte *)(accepted ? "1" : "0"), 1);
}

__declspec(dllexport) void role_reset(const Byte *arg, size_t length, Reply reply, void *slot) {
    (void)arg;
    (void)length;
    clear_colors();
    reply(slot, (const Byte *)"", 0);
}

__declspec(dllexport) int sunbird_native_init(const SunbirdApi *api) {
    return initialize(api, (const Byte *)GetModuleHandleW(NULL));
}

__declspec(dllexport) void sunbird_native_unload(void) {
    clear_tags();
    clear_colors();
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(instance);
        row_color_slot = TlsAlloc();
        return row_color_slot != TLS_OUT_OF_INDEXES;
    }
    if (reason == DLL_PROCESS_DETACH && !reserved && row_color_slot != TLS_OUT_OF_INDEXES) {
        TlsFree(row_color_slot);
    }
    return TRUE;
}


