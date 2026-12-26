/* SPDX-License-Identifier: MIT */
#include "prism_frame_mailbox.h"
#include <assert.h>
#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
static prism_frame_mailbox_t m;
static unsigned request, output;
static atomic_bool exit_worker;
static void *worker(void *unused){
    (void)unused;
    while(!atomic_load(&exit_worker)){
        if(prism_frame_phase(&m)!=PRISM_FRAME_QUEUED){sched_yield();continue;}
        unsigned value=request;
        sched_yield();
        output=value^0x1234u;
        prism_frame_complete(&m);
    }
    return NULL;
}
int main(void){
    pthread_t t;
    atomic_init(&m.phase,PRISM_FRAME_FREE);
    atomic_init(&m.cancelled,false);
    atomic_init(&exit_worker,false);
    assert(!pthread_create(&t,NULL,worker,NULL));
    for(unsigned n=0;n<20000;n++){
        assert(prism_frame_phase(&m)==PRISM_FRAME_FREE);
        request=n;
        prism_frame_publish(&m);
        if(n%3==0){
            assert(prism_frame_cancel(&m));
            assert(!prism_frame_cancel(&m));
            assert(prism_frame_phase(&m)!=PRISM_FRAME_FREE);
        }
        while(prism_frame_phase(&m)!=PRISM_FRAME_DONE)sched_yield();
        assert(output==(n^0x1234u));
        assert(prism_frame_cancelled(&m)==(n%3==0));
        prism_frame_retire(&m);
    }
    atomic_store(&exit_worker,true);
    assert(!pthread_join(t,NULL));
    puts("PASS mailbox 20000 publish/complete/cancel/retire cycles");
}
