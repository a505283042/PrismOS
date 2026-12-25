/* SPDX-License-Identifier: MIT */
/* P1.3.3.1: UI owner only, no APP ABI changes. Cooperative frame reads:
 * one bounded SD read per tick, no background worker/decoder. Mount and
 * day/night background reads remain synchronous; hardware QoS is not certified. */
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
#define FRAME_CHUNK (32u*1024u)
typedef struct { uint8_t *pixels; size_t capacity; lv_image_dsc_t dsc; } fairy_bitmap_t;
typedef struct {
    prism_actor_t clock;
    fairy_bitmap_t buf[2];
    lv_obj_t *image;
    unsigned front;
    int shown_state,shown_frame;
} fairy_slot_t;
static prism_scene_t scene;
static fairy_slot_t slots[2];
static fairy_bitmap_t background[2];
static unsigned bg_front;
static lv_obj_t *root,*bg_obj,*clock_label,*date_label,*card,*track_label,*artist_label,*progress,*elapsed_label,*duration_label;
static lv_obj_t *controls[3],*glyphs[3][2];
typedef struct {
    aster_os_file_t file;
    size_t offset,size;
    unsigned slot,back;
    prism_state_t state;
    uint16_t frame;
    bool open;
} frame_read_t;
static frame_read_t pending;
static bool ready,want_show,night,playing,player_known;
static uint32_t playback_state;
static uint64_t poll_after,day_after;
static unsigned next_slot;
static uint32_t cached_bytes;
static char song[192],artist[128];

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
static bool bitmap_finish(fairy_bitmap_t *b,size_t size,uint16_t w,uint16_t h,uint8_t cf){
    aster_icon_hdr_t hrd;
    if(aster_icon_parse(b->pixels,size,&hrd)||hrd.w!=w||hrd.h!=h||hrd.cf!=cf)return false;
    b->dsc=(lv_image_dsc_t){.header={.magic=LV_IMAGE_HEADER_MAGIC,.cf=cf==ASTER_ICON_CF_RGB565?LV_COLOR_FORMAT_RGB565:LV_COLOR_FORMAT_RGB565A8,
        .w=w,.h=h,.stride=w*2},.data_size=hrd.data_size,.data=b->pixels+ASTER_ICON_HDR_SIZE};
    return true;
}
static bool load_bitmap(fairy_bitmap_t *b,const char *path,uint16_t w,uint16_t h,uint8_t cf){
    const size_t size=(size_t)ASTER_ICON_HDR_SIZE+aster_icon_payload_size(cf,w,h);
    if(!b->pixels||size>b->capacity)return false;
    aster_os_entry_t st={0};aster_os_file_t f={0};
    if(b->dsc.data)lv_image_cache_drop(&b->dsc);
    aster_service_files_lock();
    bool ok=!aster_os_stat(path,&st)&&st.type==ASTER_OS_FILE&&st.size==size&&!aster_os_file_open(&f,path,ASTER_OS_READ);
    if(ok){ok=read_exact(&f,b->pixels,size);if(aster_os_file_close(&f))ok=false;}
    aster_service_files_unlock();
    return ok&&bitmap_finish(b,size,w,h,cf);
}
static bool actor_path(char *path,size_t size,unsigned k,prism_state_t state,uint16_t frame){
    int n=snprintf(path,size,FAIRY_ROOT "a%u_%u_%03u.asti",k,(unsigned)state,(unsigned)frame);
    return n>=0&&(size_t)n<size;
}
static void present_actor(unsigned k,unsigned b,prism_state_t state,uint16_t frame){
    fairy_slot_t *s=&slots[k];const prism_clip_t *c=&s->clock.def->clips[state];
    lv_image_set_src(s->image,&s->buf[b].dsc);
    lv_obj_set_pos(s->image,s->clock.def->x-c->ax,s->clock.def->y-c->ay);
    s->front=b;s->shown_state=state;s->shown_frame=frame;
}
static bool load_actor(unsigned k){
    fairy_slot_t *s=&slots[k];const prism_clip_t *c=&s->clock.def->clips[s->clock.state];
    unsigned b=s->front^1u;char path[100];
    if(!actor_path(path,sizeof(path),k,s->clock.state,s->clock.frame)||
       !load_bitmap(&s->buf[b],path,c->w,c->h,ASTER_ICON_CF_RGB565A8))return false;
    present_actor(k,b,s->clock.state,s->clock.frame);return true;
}
/* Only one in-flight file and never write the displayed buffer. Close on
 * state change, overlay, screen off, or hide before freeing any pixels. */
static void cancel_frame(void){
    if(pending.open){aster_service_files_lock();(void)aster_os_file_close(&pending.file);aster_service_files_unlock();}
    memset(&pending,0,sizeof(pending));
}
static bool start_frame(unsigned k){
    fairy_slot_t *s=&slots[k];const prism_clip_t *c=&s->clock.def->clips[s->clock.state];
    unsigned b=s->front^1u;fairy_bitmap_t *buf=&s->buf[b];char path[100];
    size_t size=ASTER_ICON_HDR_SIZE+aster_icon_payload_size(ASTER_ICON_CF_RGB565A8,c->w,c->h);
    if(!buf->pixels||size>buf->capacity||!actor_path(path,sizeof(path),k,s->clock.state,s->clock.frame))return false;
    if(buf->dsc.data)lv_image_cache_drop(&buf->dsc);
    aster_os_entry_t st={0};
    aster_service_files_lock();
    bool ok=!aster_os_stat(path,&st)&&st.type==ASTER_OS_FILE&&st.size==size&&!aster_os_file_open(&pending.file,path,ASTER_OS_READ);
    aster_service_files_unlock();
    if(!ok)return false;
    pending.open=true;pending.slot=k;pending.back=b;pending.state=s->clock.state;pending.frame=s->clock.frame;pending.size=size;
    return true;
}
static bool pump_frame(void){
    if(pending.open&&slots[pending.slot].clock.state!=pending.state)cancel_frame();
    if(!pending.open){
        for(unsigned i=0;i<PRISM_ACTORS;i++){
            unsigned k=(next_slot+i)%PRISM_ACTORS;fairy_slot_t *s=&slots[k];
            if(s->shown_state!=(int)s->clock.state||s->shown_frame!=(int)s->clock.frame){
                if(!start_frame(k))return false;
                break;
            }
        }
    }
    if(!pending.open)return true;
    fairy_slot_t *s=&slots[pending.slot];fairy_bitmap_t *b=&s->buf[pending.back];
    size_t n=pending.size-pending.offset;if(n>FRAME_CHUNK)n=FRAME_CHUNK;
    aster_service_files_lock();
    int got=aster_os_file_read(&pending.file,b->pixels+pending.offset,n);
    aster_service_files_unlock();
    if(got<=0||(size_t)got>n){cancel_frame();return false;}
    pending.offset+=(size_t)got;
    if(pending.offset<pending.size)return true;
    aster_service_files_lock();
    int closed=aster_os_file_close(&pending.file);
    aster_service_files_unlock();
    pending.open=false;
    const prism_clip_t *c=&s->clock.def->clips[pending.state];
    if(closed||!bitmap_finish(b,pending.size,c->w,c->h,ASTER_ICON_CF_RGB565A8)){cancel_frame();return false;}
    present_actor(pending.slot,pending.back,pending.state,pending.frame);
    next_slot=(pending.slot+1)%PRISM_ACTORS;
    cancel_frame();aster_ui_lvgl_request_frame();return true;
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
    unsigned k=lv_event_get_user_data(e)==&slots[1]?1u:0u;
    prism_actor_interact(&slots[k].clock,aster_os_uptime_ms());
}
/* Vector line icons, independent of cpfont symbol coverage. */
static const lv_point_precise_t prev_arrow[]={{16,9},{5,17},{16,25}};
static const lv_point_precise_t next_arrow[]={{5,9},{16,17},{5,25}};
static const lv_point_precise_t play_arrow[]={{9,8},{23,17},{9,26},{9,8}};
static const lv_point_precise_t prev_bar[]={{3,8},{3,26}};
static const lv_point_precise_t next_bar[]={{23,8},{23,26}};
static const lv_point_precise_t pause_left[]={{11,8},{11,26}};
static const lv_point_precise_t pause_right[]={{21,8},{21,26}};
static lv_obj_t *line_icon(lv_obj_t *parent,const lv_point_precise_t *p,uint32_t count){
    lv_obj_t *o=lv_line_create(parent);if(!o)return NULL;
    lv_line_set_points(o,p,count);lv_obj_set_size(o,30,34);lv_obj_center(o);
    lv_obj_set_style_line_width(o,3,0);lv_obj_set_style_line_rounded(o,true,0);
    lv_obj_clear_flag(o,LV_OBJ_FLAG_CLICKABLE);return o;
}
static bool button(unsigned idx,int x,lv_event_cb_t cb){
    lv_obj_t *b=lv_button_create(card);if(!b)return false;controls[idx]=b;
    lv_obj_set_size(b,58,40);lv_obj_set_pos(b,x,112);lv_obj_set_style_pad_all(b,0,0);
    lv_obj_set_style_radius(b,14,0);lv_obj_set_style_shadow_width(b,0,0);
    glyphs[idx][0]=line_icon(b,idx==0?prev_arrow:idx==1?play_arrow:next_arrow,idx==1?4:3);
    glyphs[idx][1]=line_icon(b,idx==0?prev_bar:idx==1?pause_right:next_bar,2);
    if(!glyphs[idx][0]||!glyphs[idx][1])return false;
    if(idx==1)lv_obj_add_flag(glyphs[idx][1],LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,NULL);return true;
}
static void set_play_icon(bool active){
    lv_line_set_points(glyphs[1][0],active?pause_left:play_arrow,active?2:4);
    if(active)lv_obj_remove_flag(glyphs[1][1],LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(glyphs[1][1],LV_OBJ_FLAG_HIDDEN);
}
static void color_ui(void){
    uint32_t fg=night?0xf3f0db:0x36552e,sub=night?0xb8cbd8:0x647e50;
    lv_obj_set_style_text_color(clock_label,lv_color_hex(fg),0);
    lv_obj_set_style_text_color(date_label,lv_color_hex(fg),0);
    lv_obj_set_style_bg_color(card,lv_color_hex(night?0x23374e:0xfff9e5),0);
    lv_obj_set_style_border_color(card,lv_color_hex(night?0x8da9bb:0xe5e8c6),0);
    lv_obj_set_style_text_color(track_label,lv_color_hex(fg),0);
    lv_obj_set_style_text_color(artist_label,lv_color_hex(sub),0);
    lv_obj_set_style_text_color(elapsed_label,lv_color_hex(sub),0);
    lv_obj_set_style_text_color(duration_label,lv_color_hex(sub),0);
    lv_obj_set_style_bg_color(progress,lv_color_hex(night?0x53677a:0xd7dfbd),LV_PART_MAIN);
    lv_obj_set_style_bg_color(progress,lv_color_hex(night?0xd8dfa4:0x74954c),LV_PART_INDICATOR);
    for(unsigned k=0;k<3;k++){
        lv_obj_set_style_bg_color(controls[k],lv_color_hex(night?0x48617a:0x74954c),0);
        for(unsigned j=0;j<2;j++)lv_obj_set_style_line_color(glyphs[k][j],lv_color_hex(0xffffee),0);
    }
}
static void label_change(lv_obj_t *o,const char *s,unsigned px){
    if(strcmp(lv_label_get_text(o),s)){aster_ui_font_warm(px,s);lv_label_set_text(o,s);}
}
static void update_time(bool *dark){
    static const char *const weekdays[]={"日","一","二","三","四","五","六"};
    aster_time_info_t t={.size=sizeof(t),.version=1};char s[48];
    if(!aster_ui_shell_wall_clock(&t)){
        (void)snprintf(s,sizeof(s),"%02u:%02u",(unsigned)t.hour,(unsigned)t.minute);label_change(clock_label,s,56);
        (void)snprintf(s,sizeof(s),"%u月%u日  星期%s",(unsigned)t.month,(unsigned)t.day,t.weekday<7?weekdays[t.weekday]:"?");
        label_change(date_label,s,20);*dark=t.hour<6||t.hour>=18;
    }
}
static void fmt_duration(char *out,size_t n,uint32_t ms){
    uint32_t sec=ms/1000;snprintf(out,n,"%u:%02u",(unsigned)(sec/60),(unsigned)(sec%60));
}
static void poll_media(void){
    aster_player_info_t info={.size=sizeof(info),.version=1};
    player_known=aster_player_service_info(&info)==0;
    playback_state=player_known?info.state:ASTER_PLAYER_IDLE;playing=playback_state==ASTER_PLAYER_PLAYING;
    info.title[sizeof(info.title)-1]=0;info.artist[sizeof(info.artist)-1]=0;
    const char *s=player_known&&info.title[0]?info.title:"音乐";
    const char *a=player_known&&info.artist[0]?info.artist:playback_state==ASTER_PLAYER_OPENING?"正在打开":playback_state==ASTER_PLAYER_ERROR?"播放失败":info.title[0]?"":"尚未播放";
    if(strcmp(song,s)){snprintf(song,sizeof(song),"%s",s);label_change(track_label,song,20);}
    if(strcmp(artist,a)){snprintf(artist,sizeof(artist),"%s",a);label_change(artist_label,artist,16);}
    bool valid=player_known&&info.duration_ms&&(info.mode!=ASTER_PLAYER_BLUETOOTH||(info.flags&ASTER_PLAYER_F_POSITION));
    uint32_t pos=valid?(info.position_ms>info.duration_ms?info.duration_ms:info.position_ms):0;
    int value=valid?(int)((uint64_t)pos*1000/info.duration_ms):0;
    if(lv_bar_get_value(progress)!=value)lv_bar_set_value(progress,value,LV_ANIM_OFF);
    char t[24];if(valid)fmt_duration(t,sizeof(t),pos);else strcpy(t,"--:--");label_change(elapsed_label,t,14);
    if(player_known&&info.duration_ms)fmt_duration(t,sizeof(t),info.duration_ms);else strcpy(t,"--:--");label_change(duration_label,t,14);
    set_play_icon(playing);
    for(unsigned i=0;i<3;i++){
        bool enabled=player_known&&(i!=1||playback_state==ASTER_PLAYER_PLAYING||playback_state==ASTER_PLAYER_PAUSED);
        if(enabled)lv_obj_remove_state(controls[i],LV_STATE_DISABLED);else lv_obj_add_state(controls[i],LV_STATE_DISABLED);
    }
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
    clock_label=lab(root,"--:--",28,48,232,56,0x36552e);
    date_label=lab(root,"--/--",34,125,224,20,0x36552e);
    if(!clock_label||!date_label)return false;
    bool dark=false;update_time(&dark);if(!load_bg(dark))return false;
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
    card=lv_obj_create(root);if(!card)return false;
    lv_obj_remove_style_all(card);lv_obj_set_size(card,226,164);lv_obj_set_pos(card,20,184);
    lv_obj_set_style_bg_opa(card,LV_OPA_90,0);lv_obj_set_style_radius(card,18,0);
    lv_obj_set_style_border_width(card,1,0);lv_obj_clear_flag(card,LV_OBJ_FLAG_SCROLLABLE);
    track_label=lab(card,"音乐",14,10,196,20,0x36552e);
    artist_label=lab(card,"尚未播放",14,41,196,16,0x647e50);
    progress=lv_bar_create(card);
    elapsed_label=lab(card,"--:--",14,82,94,14,0x647e50);
    duration_label=lab(card,"--:--",115,82,95,14,0x647e50);
    if(!track_label||!artist_label||!progress||!elapsed_label||!duration_label)return false;
    lv_obj_set_pos(progress,14,70);lv_obj_set_size(progress,196,6);lv_bar_set_range(progress,0,1000);
    lv_obj_set_style_text_align(duration_label,LV_TEXT_ALIGN_RIGHT,0);
    if(!button(0,14,on_prev)||!button(1,83,on_play)||!button(2,152,on_next))return false;
    color_ui();song[0]=artist[0]=0;poll_media();
    ready=true;want_show=false;poll_after=day_after=0;next_slot=0;
    aster_ui_shell_catalog_ack();aster_ui_shell_settings_on_show();aster_ui_shell_volume_discard_pending();return true;
}
static void fairy_hide(aster_ui_hide_reason_t why){
    (void)why;
    cancel_frame();
    if(root){aster_ui_shell_input_prepare_hide();aster_ui_shell_clear_for_hide();}
    root=bg_obj=clock_label=date_label=card=track_label=artist_label=progress=elapsed_label=duration_label=NULL;
    memset(controls,0,sizeof(controls));memset(glyphs,0,sizeof(glyphs));ready=want_show=false;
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
    if(!aster_ui_shell_storage_mounted()){cancel_frame();aster_ui_shell_theme_report_mount_failure();return;}
    aster_ui_shell_input_poll(fairy_touch,reset_drag);
    uint64_t now=aster_os_uptime_ms();
    aster_launcher_power_tick();
    if(aster_ui_shell_power_is_off()){
        cancel_frame();
        for(unsigned k=0;k<2;k++)prism_actor_pause(&slots[k].clock,now);
        return;
    }
    bool covered=aster_qpanel_is_open()||aster_ui_shell_settings_pages_open();
    for(unsigned k=0;k<2;k++){if(covered)prism_actor_pause(&slots[k].clock,now);else prism_actor_resume(&slots[k].clock,now);}
    if(aster_ui_fonts_poll())lv_obj_invalidate(aster_ui_lvgl_screen());
    if(now>=poll_after){poll_media();poll_after=now+500;}
    if(now>=day_after){
        bool dark=night;update_time(&dark);day_after=now+1000;
        /* Avoid a full background read during playback; apply on pause. */
        if(dark!=night&&!playing&&!covered){
            cancel_frame();
            if(!load_bg(dark)){aster_ui_shell_theme_report_mount_failure();return;}
            color_ui();
        }
    }
    for(unsigned k=0;k<PRISM_ACTORS;k++){
        prism_actor_environment(&slots[k].clock,playing,night,now);
        prism_actor_tick(&slots[k].clock,now);
    }
    if(covered)cancel_frame();
    else if(!pump_frame()){aster_ui_shell_theme_report_mount_failure();return;}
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
