#!/usr/bin/env python3
"""OTA18 performance telemetry; no additional TLS client or actuator commands."""
from pathlib import Path
import shutil,sys
assets=Path(sys.argv[1])
here=Path(__file__).resolve().parent
def replace(p,old,new):
    p=Path(p);s=p.read_text()
    assert s.count(old)==1,(str(p),old,s.count(old))
    p.write_text(s.replace(old,new))
p=assets/"mqtt-session.c"
shutil.copyfile(here/"performance.h",assets/"performance.h")
replace(p,"struct legacy_entity {", '#include "performance.h"\nstruct legacy_entity {')
# All use one snapshot JSON, bounded expiration and numeric state class.
entities=[
 ("cpu_pct","CPU total","%","measurement"),
 ("load_1","Carga media 1 min","","measurement"),
 ("load_5","Carga media 5 min","","measurement"),
 ("load_15","Carga media 15 min","","measurement"),
 ("cpu_media","CPU multimedia","%","measurement"),
 ("rss_media","RAM RSS multimedia","KiB","measurement"),
 ("cpu_mqtt","CPU MQTT","%","measurement"),
 ("rss_mqtt","RAM RSS MQTT","KiB","measurement"),
 ("cpu_portal","CPU servicios auxiliares","%","measurement"),
 ("rss_portal","RAM RSS servicios auxiliares","KiB","measurement"),
 ("cpu_recovery","CPU recuperacion","%","measurement"),
 ("rss_recovery","RAM RSS recuperacion","KiB","measurement"),
 ("soc_temperature","Temperatura SoC","°C","measurement"),
 ("main_fps","FPS principal","fps","measurement"),
 ("sub_fps","FPS secundario","fps","measurement"),
 ("main_kbps","Bitrate principal","kbit/s","measurement"),
 ("sub_kbps","Bitrate secundario","kbit/s","measurement"),
 ("main_push_fails","Fallos buffer principal","","total_increasing"),
 ("sub_push_fails","Fallos buffer secundario","","total_increasing"),
 ("rtsp_connections","Conexiones RTSP","","measurement"),
]
import json
rows=[]
for key,name,unit,stateclass in entities:
    extra={"entity_category":"diagnostic","state_class":stateclass,
           "expire_after":150,
           "value_template":"{{ value_json."+key+" if value_json."+key+" is number else 'unknown' }}"}
    if unit:extra["unit_of_measurement"]=unit
    if key=="soc_temperature":extra["device_class"]="temperature"
    fields=","+json.dumps(extra,ensure_ascii=False,separators=(",",":"))[1:-1]
    rows.append(" {"+",".join([json.dumps("sensor"),json.dumps(key),json.dumps(name),
        json.dumps("status/performance"),"NULL",json.dumps(fields,ensure_ascii=False),"0"])+"},")
replace(p,"static const struct legacy_entity legacy_entities[]={\n",
    "static const struct legacy_entity legacy_entities[]={\n"+"\n".join(rows)+"\n")
replace(p,"        const struct legacy_entity *e=&legacy_entities[i];",
    "        const struct legacy_entity *e=&legacy_entities[i];\n"
    '        if(!strcmp(e->id,"soc_temperature")&&perf_temperature()<0)continue;')
replace(p,"    long last_ping, last_telemetry=0;",
    "    long last_ping, last_telemetry=0, last_performance=0;")
replace(p,"        last_telemetry=last_ping;",
    "        if(legacy&&publish_performance(&ssl,legacy_base,last_ping)){r=-16;goto fail;}\n"
    "        last_performance=last_ping;\n        last_telemetry=last_ping;")
replace(p,"        r=recv_packet(&ssl,&type,incoming,&received);",
    "        if(legacy&&now-last_performance>=PERF_INTERVAL){\n"
    "            if(publish_performance(&ssl,legacy_base,now)){r=-16;goto fail;}\n"
    "            last_performance=now;\n        }\n"
    "        r=recv_packet(&ssl,&type,incoming,&received);")
# Export existing encoded-frame and buffer counters. This is outside the capture
# hot path, in the existing one-second sampler, once every ten ticks.
p=Path("src/stats.c")
replace(p,"#include <sys/stat.h>","#include <sys/stat.h>\n#include <fcntl.h>")
replace(p,"static void *sampler_thread(void *arg)\n{",r'''
#ifndef LSC_PERF_EXPORT
#define LSC_PERF_EXPORT "/tmp/lsc/state/performance-media"
#endif
static void performance_export(void)
{
    struct timespec now;
    struct live_counters total[2];
    int enabled[2];
    if(clock_gettime(CLOCK_MONOTONIC,&now))return;
    pthread_mutex_lock(&S.mtx);
    for(int i=0;i<2;i++){total[i]=S.live[i];enabled[i]=S.scfg[i].enabled;}
    pthread_mutex_unlock(&S.mtx);
    int clients=rtsp_server_active_clients();
    if(clients<0||clients>64)return;
    char tmp[]=LSC_PERF_EXPORT ".XXXXXX";
    int fd=mkstemp(tmp);
    if(fd<0)return;
    FILE *f=fdopen(fd,"w");
    if(!f){close(fd);unlink(tmp);return;}
    int ok=fprintf(f,"v1 %ld %ld %d %u %llu %u %d %u %llu %u %d\n",
        (long)now.tv_sec,(long)getpid(),
        enabled[0],total[0].total_frames,(unsigned long long)total[0].total_bytes,total[0].total_push_fails,
        enabled[1],total[1].total_frames,(unsigned long long)total[1].total_bytes,total[1].total_push_fails,
        clients)>0;
    if(fclose(f))ok=0;
    if(!ok||rename(tmp,LSC_PERF_EXPORT))unlink(tmp);
}
static void *sampler_thread(void *arg)
{''')
replace(p,"    (void)arg;\n    /* Align to next second boundary", "    (void)arg;\n    unsigned perf_ticks=0;\n    /* Align to next second boundary")
replace(p,"        sample_tick();", "        sample_tick();\n        if(++perf_ticks>=10){perf_ticks=0;performance_export();}")
replace(assets/"hardware.html","OTA17 · Control local autenticado","OTA18 · Control local autenticado")
print("PASS OTA18 existing MQTT session and encoder counters patched")
