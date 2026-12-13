/* SPDX-License-Identifier: GPL-2.0-only */
#include "../observer/discovery.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static void one(struct obs_discovery *d)
{
    assert(obs_discovery_begin(d, 71, 3, 100, true));
    assert(obs_discovery_note(d, 10));
    assert(obs_discovery_bind(d, 10, 99));
}
int main(void)
{
    struct obs_discovery d = {0}, out;
    one(&d);
    assert(!obs_discovery_read(&d,71,3,100,&out));
    assert(obs_discovery_finish(&d,71,3,200,true,1));
    assert(obs_discovery_read(&d,71,3,5099,&out));
    assert(out.serial == 1 && out.captured_ms == 100 && out.completed_ms == 200);
    assert(!obs_discovery_read(&d,71,3,5100,&out) && !out.serial);
    assert(!obs_discovery_read(&d,71,4,200,&out));
    assert(!obs_discovery_read(&d,72,3,200,&out));
    assert(!obs_discovery_read(&d,71,3,199,&out));
    assert(!obs_discovery_begin(&d,71,3,300,true));
    assert(!obs_discovery_read(&d,71,3,300,&out));
    puts("PASS discovery original clock, session/config fences, exact expiry and no refresh");
    memset(&d,0,sizeof(d));
    assert(!obs_discovery_begin(&d,71,3,100,false));
    assert(!obs_discovery_begin(&d,71,3,100,true));
    memset(&d,0,sizeof(d)); one(&d);
    assert(!obs_discovery_finish(&d,71,3,200,false,1));
    memset(&d,0,sizeof(d)); one(&d);
    obs_discovery_invalidate(&d);
    assert(!obs_discovery_finish(&d,71,3,200,true,1));
    memset(&d,0,sizeof(d)); one(&d);
    assert(!obs_discovery_note(&d,10));
    assert(!obs_discovery_finish(&d,71,3,200,true,1));
    memset(&d,0,sizeof(d)); one(&d);
    assert(!obs_discovery_finish(&d,71,3,200,true,0));
    puts("PASS discovery subscription/terminal failure, event, duplicate and missing membership");
    memset(&d,0,sizeof(d));
    assert(obs_discovery_begin(&d,71,3,100,true));
    assert(obs_discovery_finish(&d,71,3,200,true,0));
    assert(obs_discovery_read(&d,71,3,200,&out) && !out.count);
    memset(&d,0,sizeof(d));
    assert(obs_discovery_begin(&d,71,3,100,true));
    for (unsigned int i=0; i<OBS_LIFE_AP_MAX; ++i) {
        assert(obs_discovery_note(&d,i+1));
        assert(obs_discovery_bind(&d,i+1,i+100));
    }
    assert(!obs_discovery_note(&d,17));
    assert(!obs_discovery_finish(&d,71,3,200,true,16));
    printf("PASS discovery empty and overflow fail closed; native bytes=%zu\n",sizeof(d));
    return 0;
}
