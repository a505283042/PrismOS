/* SPDX-License-Identifier: MIT */
/* P1.3.3 local experimental theme, no APP ABI changes. UI owner only.
 * No PNG decoder, no network, no independent UI task. Bounded synchronous
 * SD reads for this first slice; real playback/QoS must be measured before
 * enabling the experiment on hardware. */
#include "ui_theme.h"
#include "ui_shell.h"
#include "ui_shell_input.h"
#include "ui_shell_lifecycle.h"
#include "ui_shell_settings.h"
#include "ui_shell_state.h"
#include "ui_lvgl.h"
#include "ui_font.h"
#include "gesture.h"
#include "aster_os.h"
#include "aster_player_service.h"
#include "prism_actor_runtime.h"
#include <aster/icon.h>
#include <src/misc/cache/instance/lv_image_cache.h>
#include <stdio.h>
#include <string.h>

#define FAIRY_ROOT "/SD:/prism/themes/fairy/"
#define BG_BYTES (460u*460u*2u)
typedef struct { uint8_t *pixels; size_t capacity; lv_image_dsc_t dsc; } fairy_bitmap_t;
typedef struct {
    prism_actor_t clock;
    fairy_bitmap_t buf[2];
    lv_obj_t *image;
    unsigned front;
    int shown_state,shown_frame;
    uint64_t tap_until;
} fairy_slot_t;
static prism_scene_t scene;
static fairy_slot_t slots[2];
static fairy_bitmap_t background[2];
static unsigned bg_front;
static lv_obj_t *root,*bg_obj,*clock_label,*date_label,*track_label,*play_label;
static bool ready,want_show,night,playing,player_known;
static uint32_t playback_state;
static uint64_t poll_after,day_after;
static unsigned next_slot;
static uint32_t cached_bytes;
static char song[192];

static bool read_exact(aster_os_file_t *f,void *buf,size_t n){
    uint8_t *p=buf;
    while(n){size_t chunk=n>16384?16384:n;int got=aster_os_file_read(f,p,chunk);if(got<=0||(size_t)got>chunk)return false;p+=got;n-=(size_t)got;}
    return true;
}
static bool read_scene(void){
    uint8_t raw[PRISM_SCENE_SIZE];aster_os_file_t f={0};aster_os_entry_t st={0};
    aster_service_files_lock();
    bool ok=!aster_os_stat(FAIRY_ROOT "scene.prac",&st)&&st.type==ASTER_OS_FILE&&st.size==sizeof(raw)&&
        !aster_os_file_open(&f,FAIRY_ROOT "scene.prac",ASTER_OS_READ);
    if(ok){ok=read_exact(&f,raw,sizeof(raw));if(aster_os_file_close(&f))ok=false;}
    aster_service_files_unlock();
    return ok&&prism_scene_parse(&scene,raw,sizeof(raw));
}
bool aster_ui_theme_fairy_available(void){
    aster_os_entry_t st={0};
    return aster_ui_shell_storage_mounted()&&!aster_os_stat(FAIRY_ROOT "scene.prac",&st)&&st.type==ASTER_OS_FILE&&st.size==PRISM_SCENE_SIZE;
}
static bool reserve(fairy_bitmap_t *b,size_t cap){
    b->pixels=aster_os_alloc_external(cap+ASTER_ICON_HDR_SIZE);
    if(!b->pixels)return false;
    b->capacity=cap+ASTER_ICON_HDR_SIZE;cached_bytes+=(uint32_t)b->capacity;return true;
}
static void drop(fairy_bitmap_t *b){
    if(b->pixels){if(b->dsc.data)lv_image_cache_drop(&b->dsc);aster_os_free_external(b->pixels);cached_bytes-=(uint32_t)b->capacity;}
    memset(b,0,sizeof(*b));
}
static bool load_bitmap(fairy_bitmap_t *b,const char *path,uint16_t w,uint16_t h,uint8_t cf){
    const size_t size=(size_t)ASTER_ICON_HDR_SIZE+aster_icon_payload_size(cf,w,h);
    if(!b->pixels||size>b->capacity)return false;
    aster_os_entry_t st={0};aster_os_file_t f={0};aster_icon_hdr_t hrd;
    if(b->dsc.data)lv_image_cache_drop(&b->dsc);
    aster_service_files_lock();
    bool ok=!aster_os_stat(path,&st)&&st.type==ASTER_OS_FILE&&st.size==size&&!aster_os_file_open(&f,path,ASTER_OS_READ);
    if(ok){ok=read_exact(&f,b->pixels,size);if(aster_os_file_close(&f))ok=false;}
    aster_service_files_unlock();
    if(!ok||aster_icon_parse(b->pixels,size,&hrd)||hrd.w!=w||hrd.h!=h||hrd.cf!=cf)return false;
    b->dsc=(lv_image_dsc_t){.header={.magic=LV_IMAGE_HEADER_MAGIC,.cf=cf==ASTER_ICON_CF_RGB565?LV_COLOR_FORMAT_RGB565:LV_COLOR_FORMAT_RGB565A8,
        .w=w,.h=h,.stride=w*2},.data_size=hrd.data_size,.data=b->pixels+ASTER_ICON_HDR_SIZE};
    return true;
}
static bool load_actor(unsigned k){
    fairy_slot_t *s=&slots[k];const prism_clip_t *c=&s->clock.def->clips[s->clock.state];
    unsigned b=s->front^1u;char path[100];
    int n=snprintf(path,sizeof(path),FAIRY_ROOT "a%u_%u_%03u.asti",k,(unsigned)s->clock.state,(unsigned)s->clock.frame);
    if(n<0||(size_t)n>=sizeof(path)||!load_bitmap(&s->buf[b],path,c->w,c->h,ASTER_ICON_CF_RGB565A8))return false;
    lv_image_set_src(s->image,&s->buf[b].dsc);
    lv_obj_set_pos(s->image,s->clock.def->x-c->ax,s->clock.def->y-c->ay);
    s->front=b;s->shown_state=s->clock.state;s->shown_frame=s->clock.frame;return true;
}
static bool load_bg(bool dark){
    unsigned b=bg_front^1u;
    if(!background[b].pixels&&!reserve(&background[b],BG_BYTES))return false;
    if(!load_bitmap(&background[b],dark?FAIRY_ROOT "night.asti":FAIRY_ROOT "day.asti",460,460,ASTER_ICON_CF_RGB565))return false;
    lv_image_set_src(bg_obj,&background[b].dsc);bg_front=b;night=dark;
    /* LVGL draws synchronously from the selected descriptor on the UI owner;
     * display DMA owns the LVGL display buffer, not actor/source storage. */
    drop(&background[b^1u]);return true;
}
static lv_obj_t *lab(lv_obj_t *parent,const char *text,int x,int y,int w,unsigned px,uint32_t color){
    lv_obj_t *o=lv_label_create(parent);if(!o)return NULL;
    lv_obj_set_pos(o,x,y);lv_obj_set_width(o,w);lv_obj_set_style_text_font(o,aster_ui_font(px),0);
    lv_obj_set_style_text_color(o,lv_color_hex(color),0);lv_label_set_long_mode(o,LV_LABEL_LONG_MODE_DOTS);
    aster_ui_font_warm(px,text);lv_label_set_text(o,text);return o;
}
static void media_control(uint32_t command){
    aster_player_request_t q={.size=sizeof(q),.version=1,.command=command};
    if(player_known)(void)aster_player_service_control(&q);
}
static void on_prev(lv_event_t *e){(void)e;media_control(ASTER_PLAYER_PREVIOUS);}
static void on_next(lv_event_t *e){(void)e;media_control(ASTER_PLAYER_NEXT);}
static void on_play(lv_event_t *e){(void)e;if(playback_state==ASTER_PLAYER_PLAYING)media_control(ASTER_PLAYER_PAUSE);else if(playback_state==ASTER_PLAYER_PAUSED)media_control(ASTER_PLAYER_RESUME);}
static void tap(lv_event_t *e){
    unsigned k=lv_event_get_user_data(e)==&slots[1]?1u:0u;uint64_t now=aster_os_uptime_ms();
    prism_actor_select(&slots[k].clock,PR_TAP,now);
    slots[k].tap_until=now+1000u*slots[k].clock.def->clips[PR_TAP].count/slots[k].clock.def->fps;
}
static lv_obj_t *button(lv_obj_t *p,const char *text,int x,lv_event_cb_t cb){
    lv_obj_t *b=lv_button_create(p);if(!b)return NULL;
    lv_obj_set_size(b,56,38);lv_obj_set_pos(b,x,70);lv_obj_set_style_bg_color(b,lv_color_hex(0x74954c),0);
    lv_obj_t *l=lab(b,text,0,0,54,16,0xffffff);if(!l)return NULL;
    lv_obj_set_style_text_align(l,LV_TEXT_ALIGN_CENTER,0);lv_obj_center(l);lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,NULL);return l;
}
static void update_time(bool *dark){
    aster_time_info_t t={.size=sizeof(t),.version=1};char s[40];
    if(!aster_ui_shell_wall_clock(&t)){
        (void)snprintf(s,sizeof(s),"%02u:%02u",(unsigned)t.hour,(unsigned)t.minute);lv_label_set_text(clock_label,s);
        (void)snprintf(s,sizeof(s),"%02u/%02u",(unsigned)t.month,(unsigned)t.day);lv_label_set_text(date_label,s);
        *dark=t.hour<6||t.hour>=18;
    }
}
static void poll_media(void){
    aster_player_info_t info={.size=sizeof(info),.version=1};
    player_known=aster_player_service_info(&info)==0;
    playback_state=player_known?info.state:ASTER_PLAYER_IDLE;playing=playback_state==ASTER_PLAYER_PLAYING;
    info.title[sizeof(info.title)-1]=0;
    const char *s=player_known&&info.title[0]?info.title:"Music";
    if(strcmp(song,s)){snprintf(song,sizeof(song),"%s",s);aster_ui_font_warm(16,song);lv_label_set_text(track_label,song);}
    const char *p=playing?"II":">";
    if(strcmp(lv_label_get_text(play_label),p))lv_label_set_text(play_label,p);
}
static bool fairy_show(void){
    if(ready)return true;
    if(!aster_ui_shell_storage_mounted()||!read_scene())return false;
    aster_ui_shell_input_prepare_show();
    if(aster_ui_lvgl_width()!=460||aster_ui_lvgl_height()!=460||
       aster_ui_lvgl_layout_width()!=460||aster_ui_lvgl_layout_height()!=460)return false;
    aster_ui_fonts_prepare(460,460,"Music");
    aster_ui_shell_clear_for_show();
    root=lv_obj_create(aster_ui_lvgl_screen());if(!root)return false;
    lv_obj_remove_style_all(root);lv_obj_set_size(root,460,460);lv_obj_set_pos(root,0,0);lv_obj_clear_flag(root,LV_OBJ_FLAG_SCROLLABLE);
    bg_obj=lv_image_create(root);if(!bg_obj)return false;
    clock_label=lab(root,"--:--",30,55,210,48,0x36552e);
    date_label=lab(root,"--/--",36,122,180,20,0x36552e);
    if(!clock_label||!date_label)return false;
    bool dark=false;update_time(&dark);if(!load_bg(dark))return false;
    lv_obj_set_style_text_color(clock_label,lv_color_hex(night?0xe6ebcb:0x36552e),0);
    lv_obj_set_style_text_color(date_label,lv_color_hex(night?0xe6ebcb:0x36552e),0);
    uint64_t now=aster_os_uptime_ms();
    for(unsigned k=0;k<2;k++){
        fairy_slot_t *s=&slots[k];prism_actor_init(&s->clock,&scene.actors[k],now);
        uint32_t cap=prism_actor_max_bytes(&scene.actors[k]);
        if(!reserve(&s->buf[0],cap)||!reserve(&s->buf[1],cap))return false;
        s->image=lv_image_create(root);if(!s->image)return false;
        lv_obj_add_flag(s->image,LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(s->image,tap,LV_EVENT_CLICKED,s);
        if(!load_actor(k))return false;
    }
    lv_obj_t *card=lv_obj_create(root);if(!card)return false;
    lv_obj_remove_style_all(card);lv_obj_set_size(card,226,125);lv_obj_set_pos(card,20,205);
    lv_obj_set_style_bg_color(card,lv_color_hex(0xfff9e5),0);
    lv_obj_set_style_bg_opa(card,LV_OPA_90,0);lv_obj_set_style_radius(card,18,0);lv_obj_clear_flag(card,LV_OBJ_FLAG_SCROLLABLE);
    track_label=lab(card,"Music",15,20,196,16,0x36552e);
    if(!track_label||!button(card,"|<",17,on_prev)||!(play_label=button(card,">",85,on_play))||!button(card,">|",153,on_next))return false;
    ready=true;want_show=false;poll_after=day_after=0;next_slot=0;song[0]=0;
    aster_ui_shell_catalog_ack();aster_ui_shell_settings_on_show();aster_ui_shell_volume_discard_pending();return true;
}
static void fairy_hide(aster_ui_hide_reason_t why){
    (void)why;
    if(root){aster_ui_shell_input_prepare_hide();aster_ui_shell_clear_for_hide();}
    root=bg_obj=clock_label=date_label=track_label=play_label=NULL;ready=want_show=false;
    for(unsigned k=0;k<2;k++){drop(&slots[k].buf[0]);drop(&slots[k].buf[1]);memset(&slots[k],0,sizeof(slots[k]));drop(&background[k]);}
    bg_front=0;playing=player_known=false;playback_state=0;cached_bytes=0;
}
static void fairy_touch(const aster_touch_evt_t *e){
    bool pressed=e->action!=ASTER_TOUCH_UP;
    uint32_t allow=aster_qpanel_allow(true);if(!aster_qpanel_is_open())allow|=ASTER_GEST_ALLOW_PAGE;
    aster_gest_t g=aster_gesture_feed(e->x,e->y,pressed,allow,aster_ui_lvgl_height());
    aster_ui_lvgl_pointer(e->x,e->y,pressed);
    if(aster_qpanel_on_gesture(g,ASTER_QPANEL_OVER_LAUNCHER))lv_indev_wait_release(aster_ui_lvgl_indev());
    else if(g==ASTER_GEST_PAGE_NEXT||g==ASTER_GEST_PAGE_PREV){lv_indev_wait_release(aster_ui_lvgl_indev());aster_ui_shell_theme_request_id("flux");}
}
static void reset_drag(void){}
static void fairy_tick(void){
    if(aster_ui_shell_boot_frame_consumed(ready))return;
    if(!ready&&want_show){
        want_show=false;
        if(!fairy_show()){fairy_hide(ASTER_UI_HIDE_REFRESH);aster_ui_shell_theme_report_mount_failure();return;}
    }
    if(!ready)return;
    aster_ui_shell_input_poll(fairy_touch,reset_drag);
    uint64_t now=aster_os_uptime_ms();
    aster_launcher_power_tick();
    if(aster_ui_shell_power_is_off()){
        for(unsigned k=0;k<2;k++)prism_actor_pause(&slots[k].clock,now);
        return;
    }
    for(unsigned k=0;k<2;k++)prism_actor_resume(&slots[k].clock,now);
    if(aster_ui_fonts_poll())lv_obj_invalidate(aster_ui_lvgl_screen());
    if(now>=poll_after){poll_media();poll_after=now+500;}
    if(now>=day_after){
        bool dark=night;update_time(&dark);day_after=now+1000;
        /* First slice: avoid a 423 KiB read during playback. Apply on pause
         * or remount; native async IO is a separate acceptance gate. */
        if(dark!=night&&!playing&&!aster_qpanel_is_open()){
            if(!load_bg(dark)){aster_ui_shell_theme_report_mount_failure();return;}
            lv_obj_set_style_text_color(clock_label,lv_color_hex(night?0xe6ebcb:0x36552e),0);
            lv_obj_set_style_text_color(date_label,lv_color_hex(night?0xe6ebcb:0x36552e),0);
        }
    }
    for(unsigned k=0;k<2;k++){
        fairy_slot_t *s=&slots[k];if(now>=s->tap_until){
            prism_state_t state=playing?PR_MUSIC:night?PR_SLEEP:PR_IDLE;
            prism_actor_select(&s->clock,state,now);
        }
        prism_actor_tick(&s->clock,now);
    }
    /* At most one bounded frame read per UI tick. Prefer input/visible
     * updates. While panel is open, leave sprites cached. */
    if(!aster_qpanel_is_open())for(unsigned i=0;i<2;i++){
        unsigned k=(next_slot+i)%2;fairy_slot_t *s=&slots[k];
        if(s->shown_state!=(int)s->clock.state||s->shown_frame!=(int)s->clock.frame){
            if(!load_actor(k)){aster_ui_shell_theme_report_mount_failure();return;}
            next_slot=(k+1)%2;aster_ui_lvgl_request_frame();break;
        }
    }
    aster_ui_shell_catalog_ack();aster_ui_shell_settings_flush_brightness();aster_ui_shell_volume_flush();
    aster_ui_shell_settings_tick();if(!aster_ui_shell_power_is_off())aster_ui_lvgl_pump();
}
static int fairy_init(void){return 0;}
static void request_show(void){want_show=true;}
static void page(int p){if(p)aster_ui_shell_theme_request_id("flux");}
static void step(int d){if(d)aster_ui_shell_theme_request_id("flux");}
static bool visible(void){return ready;}
static bool can_switch(void){return ready;}
static uint32_t wait_ms(void){return aster_ui_shell_power_is_off()?25:10;}
static void palette(aster_qpanel_palette_t *out){*out=night?(aster_qpanel_palette_t){.bg=0x253047,.fg=0xfff9e5,.dim=0xadc5ce,.surface=0x37445b,.accent=0xc9ce91}:(aster_qpanel_palette_t){.bg=0xfff9e5,.fg=0x36552e,.dim=0x78865a,.surface=0xe6ebcb,.accent=0x74954c};}
static void stats(uint32_t *a,uint32_t *b,uint32_t *c){*a=*b=0;*c=cached_bytes;}
const aster_ui_theme_t aster_ui_theme_fairy={
 .id="fairy",.name="Fairy (experimental)",.init=fairy_init,.show=fairy_show,.hide=fairy_hide,
 .request_show=request_show,.show_page=page,.step_page=step,.tick=fairy_tick,.idle_wait_ms=wait_ms,
 .is_visible=visible,.can_switch=can_switch,.palette=palette,.art_stats=stats,
};
