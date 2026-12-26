/* SPDX-License-Identifier: MIT */
#include "prism_scene_view.h"
#include "aster_os.h"
#include "aster_services.h"
#ifdef PRISM_AUDIO_PRIORITY_LOAD
#include "aster_audio_io_qos.h"
#endif
#include <aster/icon.h>
#include <src/misc/cache/instance/lv_image_cache.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

#ifndef PRISM_AUDIO_PRIORITY_LOAD
static bool read_exact(aster_os_file_t *f,void *buf,size_t n){
    uint8_t *p=buf;
    while(n){
        size_t chunk=n>16384?16384:n;
        int got=aster_os_file_read(f,p,chunk);
        if(got<=0||(size_t)got>chunk)return false;
        p+=got;n-=(size_t)got;
    }
    return true;
}
#endif
bool prism_scene_path(char *out,size_t size,const char *root,const char *relative){
    int n=snprintf(out,size,"%s%s",root,relative);
    return n>=0&&(size_t)n<size;
}
static int read_blob(const char *path,void *buf,size_t capacity,size_t *actual,const atomic_bool *cancel){
#ifdef PRISM_AUDIO_PRIORITY_LOAD
    if(!aster_audio_io_qos_wait(cancel))return -EAGAIN;
#else
    (void)cancel;
#endif
    aster_os_entry_t st={0};aster_os_file_t file={0};
    aster_service_files_lock();
    int status=aster_os_stat(path,&st);
    if(!status){
        if(st.type!=ASTER_OS_FILE||!st.size||st.size>capacity)status=-EINVAL;
        else{
            status=aster_os_file_open(&file,path,ASTER_OS_READ);
            /* An entry existed: distinguish a later open/read failure from
             * initial ENOENT, which alone permits legacy fallback. */
            if(status)status=-EIO;
            else{
#ifdef PRISM_AUDIO_PRIORITY_LOAD
                /* A full 460x460 background used to hold this lock for
                 * every chunk. Release before waiting for audio and I/O.
                 * One file owner, no shared seek cursor. */
                aster_service_files_unlock();
                size_t done=0;
                while(done<(size_t)st.size && aster_audio_io_qos_wait(cancel)){
                    size_t n=(size_t)st.size-done;
                    if(n>ASTER_AUDIO_QOS_CHUNK)n=ASTER_AUDIO_QOS_CHUNK;
                    aster_service_files_lock();
                    int got=aster_os_file_read(&file,(uint8_t *)buf+done,n);
                    aster_service_files_unlock();
                    if(got<=0||(size_t)got>n)break;
                    done+=(size_t)got;
                    if(done<(size_t)st.size)aster_audio_io_qos_yield();
                }
                bool ok=done==(size_t)st.size && !(cancel&&atomic_load(cancel));
                aster_service_files_lock();
#else
                bool ok=read_exact(&file,buf,(size_t)st.size);
#endif
                int close_status=aster_os_file_close(&file);
                status=ok&&!close_status?0:-EIO;
                if(!status)*actual=(size_t)st.size;
            }
        }
    }
    aster_service_files_unlock();
    return status;
}
bool prism_scene_read_cancel(const char *root,prism_scene_t *scene,prism_layout_t *layout,const atomic_bool *cancel){
    char path[PRISM_RESOURCE_PATH_MAX];uint8_t raw[PRISM_LAYOUT_MAX];size_t n=0;
    if(!prism_scene_path(path,sizeof(path),root,"scene.prac")||
       read_blob(path,raw,PRISM_SCENE_SIZE,&n,cancel)||!prism_scene_parse(scene,raw,n)){
        aster_service_logf(2,"scene: invalid scene.prac");return false;
    }
    if(!prism_scene_path(path,sizeof(path),root,"scene.prsc"))return false;
    int status=read_blob(path,raw,sizeof(raw),&n,cancel);
    if(status==-ENOENT){prism_layout_default(layout,scene);return true;}
    if(status||!prism_layout_parse(layout,raw,n)){
        aster_service_logf(2,"scene: invalid scene.prsc");return false;
    }
    return true;
}
bool prism_scene_read(const char *root,prism_scene_t *scene,prism_layout_t *layout){
    return prism_scene_read_cancel(root,scene,layout,NULL);
}
static prism_bitmap_stats_t bitmap_stats;
prism_bitmap_stats_t prism_bitmap_stats(void){return bitmap_stats;}
bool prism_bitmap_reserve(prism_bitmap_t *b,size_t cap,uint32_t *bytes){
    if(b->pixels||cap>UINT32_MAX-ASTER_ICON_HDR_SIZE)return false;
    b->pixels=aster_os_alloc_external(cap+ASTER_ICON_HDR_SIZE);
    if(!b->pixels)return false;
    b->capacity=cap+ASTER_ICON_HDR_SIZE;*bytes+=(uint32_t)b->capacity;
    bitmap_stats.live+=(uint32_t)b->capacity;bitmap_stats.allocs++;
    if(bitmap_stats.live>bitmap_stats.peak)bitmap_stats.peak=bitmap_stats.live;
    return true;
}
void prism_bitmap_drop(prism_bitmap_t *b,uint32_t *bytes){
    if(b->pixels){
        if(b->dsc.data)lv_image_cache_drop(&b->dsc);
        aster_os_free_external(b->pixels);*bytes-=(uint32_t)b->capacity;
        bitmap_stats.live-=(uint32_t)b->capacity;bitmap_stats.frees++;
    }
    memset(b,0,sizeof(*b));
}
bool prism_bitmap_finish(prism_bitmap_t *b,size_t size,uint16_t w,uint16_t h,uint8_t cf){
    aster_icon_hdr_t hrd;
    if(!b->pixels||size>b->capacity||aster_icon_parse(b->pixels,size,&hrd)||
       hrd.w!=w||hrd.h!=h||hrd.cf!=cf)return false;
    b->dsc=(lv_image_dsc_t){.header={.magic=LV_IMAGE_HEADER_MAGIC,
        .cf=cf==ASTER_ICON_CF_RGB565?LV_COLOR_FORMAT_RGB565:LV_COLOR_FORMAT_RGB565A8,
        .w=w,.h=h,.stride=w*2},.data_size=hrd.data_size,.data=b->pixels+ASTER_ICON_HDR_SIZE};
    return true;
}
bool prism_bitmap_load_cancel(prism_bitmap_t *b,const char *path,uint16_t w,uint16_t h,uint8_t cf,const atomic_bool *cancel){
    size_t size=(size_t)ASTER_ICON_HDR_SIZE+aster_icon_payload_size(cf,w,h),actual=0;
    if(!b->pixels||size>b->capacity)return false;
    if(b->dsc.data)lv_image_cache_drop(&b->dsc);
    return !read_blob(path,b->pixels,size,&actual,cancel)&&actual==size&&prism_bitmap_finish(b,size,w,h,cf);
}
bool prism_bitmap_load(prism_bitmap_t *b,const char *path,uint16_t w,uint16_t h,uint8_t cf){
    return prism_bitmap_load_cancel(b,path,w,h,cf,NULL);
}
bool prism_scene_view_prepare(prism_scene_view_t *v,const prism_layout_t *layout,const char *root,bool night,const atomic_bool *cancel){
    v->layout=layout;v->root_dir=root;
    for(unsigned i=0;i<layout->count;i++){
        const prism_layer_t *l=&layout->layers[i];prism_layer_view_t *s=&v->layers[i];
        if(cancel&&atomic_load(cancel))return false;
        if(!prism_layer_visible(l,night)||(l->kind!=PR_LAYER_BACKGROUND&&l->kind!=PR_LAYER_IMAGE))continue;
        uint8_t cf=l->kind==PR_LAYER_BACKGROUND?ASTER_ICON_CF_RGB565:ASTER_ICON_CF_RGB565A8;
        unsigned next=s->front^1u;prism_bitmap_t *b=&s->buffers[next];
        char path[PRISM_RESOURCE_PATH_MAX];
        if(!prism_scene_path(path,sizeof(path),root,prism_layer_asset(l,night))||
           !prism_bitmap_reserve(b,aster_icon_payload_size(cf,l->w,l->h),&v->bytes)||
           !prism_bitmap_load_cancel(b,path,l->w,l->h,cf,cancel))return false;
        s->front=next;s->loaded=true;s->night=night;
    }
    return true;
}
bool prism_scene_view_create(prism_scene_view_t *v,lv_obj_t *parent,const prism_layout_t *layout,const char *root){
    v->layout=layout;v->root_dir=root;
    v->root=lv_obj_create(parent);if(!v->root)return false;
    lv_obj_remove_style_all(v->root);lv_obj_set_size(v->root,PRISM_SCREEN,PRISM_SCREEN);lv_obj_set_pos(v->root,0,0);
    lv_obj_clear_flag(v->root,LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_CLICKABLE);
    for(unsigned i=0;i<layout->count;i++){
        const prism_layer_t *l=&layout->layers[i];prism_layer_view_t *s=&v->layers[i];
        s->obj=l->kind==PR_LAYER_SHADOW?lv_obj_create(v->root):lv_image_create(v->root);
        if(!s->obj)return false;
        lv_obj_clear_flag(s->obj,LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_CLICKABLE);
        if(l->kind==PR_LAYER_SHADOW){
            lv_obj_remove_style_all(s->obj);lv_obj_set_size(s->obj,l->w,l->h);
            lv_obj_set_style_bg_color(s->obj,lv_color_hex(l->color),0);
            lv_obj_set_style_bg_opa(s->obj,l->opacity,0);
            lv_obj_set_style_radius(s->obj,LV_RADIUS_CIRCLE,0);
        }else lv_obj_set_style_image_opa(s->obj,l->opacity,0);
        lv_obj_set_pos(s->obj,l->x,l->y);
        if(s->loaded)lv_image_set_src(s->obj,&s->buffers[s->front].dsc);
    }
    return true;
}
static bool apply_image(prism_scene_view_t *v,unsigned i,bool night){
    const prism_layer_t *l=&v->layout->layers[i];prism_layer_view_t *s=&v->layers[i];
    const char *asset=prism_layer_asset(l,night);
    if(s->loaded&&!strcmp(asset,prism_layer_asset(l,s->night)))return true;
    uint8_t cf=l->kind==PR_LAYER_BACKGROUND?ASTER_ICON_CF_RGB565:ASTER_ICON_CF_RGB565A8;
    unsigned next=s->front^1u;prism_bitmap_t *b=&s->buffers[next];
    char path[PRISM_RESOURCE_PATH_MAX];
    if(!prism_scene_path(path,sizeof(path),v->root_dir,asset)||
       !prism_bitmap_reserve(b,aster_icon_payload_size(cf,l->w,l->h),&v->bytes)||
       !prism_bitmap_load(b,path,l->w,l->h,cf)){
        aster_service_logf(2,"scene: layer %u asset failed: %s",i,asset);
        return false;
    }
    lv_image_set_src(s->obj,&b->dsc);s->front=next;s->loaded=true;s->night=night;
    prism_bitmap_drop(&s->buffers[next^1u],&v->bytes);return true;
}
bool prism_scene_view_apply(prism_scene_view_t *v,bool night){
    for(unsigned i=0;i<v->layout->count;i++){
        const prism_layer_t *l=&v->layout->layers[i];prism_layer_view_t *s=&v->layers[i];
        if(!prism_layer_visible(l,night)){lv_obj_add_flag(s->obj,LV_OBJ_FLAG_HIDDEN);continue;}
        if((l->kind==PR_LAYER_BACKGROUND||l->kind==PR_LAYER_IMAGE)&&!apply_image(v,i,night))return false;
        lv_obj_remove_flag(s->obj,LV_OBJ_FLAG_HIDDEN);
    }
    return true;
}
lv_obj_t *prism_scene_view_actor(const prism_scene_view_t *v,unsigned slot){
    if(!prism_layout_actor(v->layout,slot))return NULL;
    return v->layers[v->layout->actor_index[slot]].obj;
}
void prism_scene_view_release(prism_scene_view_t *v){
    for(unsigned i=0;i<PRISM_LAYER_MAX;i++)for(unsigned j=0;j<2;j++)
        prism_bitmap_drop(&v->layers[i].buffers[j],&v->bytes);
    memset(v,0,sizeof(*v));
}
