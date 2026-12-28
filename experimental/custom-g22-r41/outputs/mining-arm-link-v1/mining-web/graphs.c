/* Authenticated CGI helper. Export only derived counters from the latest
 * observation window. No access to hardware, proposals or pool credentials. */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifndef ROOT
#define ROOT "/var/run/g1-tuned/"
#endif
typedef unsigned long long U;
static const char *keys[]={"frames","ack_writes","duplicates","sent","accepted","rejected_incl_stale","stale","unknown"};
#define N (sizeof keys / sizeof *keys)
static int number(const char *s,const char *key,U *v){
    char pattern[64],*end;
    snprintf(pattern,sizeof pattern,"\"%s\":",key);
    const char *p=strstr(s,pattern);
    if(!p)return 0;
    p+=strlen(pattern);
    if(*p<'0'||*p>'9') return 0;
    errno=0;
    *v=strtoull(p,&end,10);
    return !errno && (*end==','||*end=='}') && !strstr(end,pattern);
}
static int delivery(U first,U last,U out[N],U *lo,U *hi){
    DIR *dir=opendir(ROOT "runs");
    if(!dir)return 0;
    struct dirent *e;
    U newest=0;
    int match=0;
    while((e=readdir(dir))){
        char path[512],buf[2048];
        if(strlen(e->d_name)!=19 || strncmp(e->d_name,"tuned-",6) || strcmp(e->d_name+14,".json"))continue;
        snprintf(path,sizeof path,ROOT "runs/%s",e->d_name);
        FILE *f=fopen(path,"r");
        if(!f)continue;
        int full=fgets(buf,sizeof buf,f) && strstr(buf,"}\n");
        fclose(f);
        U start,end,dispatch;
        if(!full || !number(buf,"start_ns",&start)|| !number(buf,"end_ns",&end)||end<=newest)continue;
        newest=end;
        match=number(buf,"first_dispatch_ns",&dispatch) && dispatch>=start && dispatch<end &&
              start/1000000<=first && first<=end/1000000 && last<=end/1000000+3000;
        if(match){ *lo=(dispatch+999999)/1000000; *hi=end/1000000; }
        for(size_t i=0;match && i<N;i++)match=number(buf,keys[i],out+i);
    }
    closedir(dir);
    return match;
}
static int prom;
static void field(const char *key,double value){
    if(prom){
        if(value>=0)printf("g1_tuned_%s %.12g\n",key,value);
    }else{
        printf(",\"%s\":",key);
        if(value>=0)printf("%.12g",value);else printf("null");
    }
}
int main(int argc,char **argv){
    prom=argc==2 && !strcmp(argv[1],"metrics");
    FILE *f=fopen(ROOT "graphs","r");
    if(!f)return 1;
    U counters[N],lo=0,hi=0,target=0;
    int done=0;
again: ;
    int prior_ok=0;
    U pid=0,first=0,last=0,covered=0,delta=0,drops=0,gaps=0,prev=0,tick=0,mid=0;
    char line[256],extra;
    while(fgets(line,sizeof line,f)){
        U p,a,t,x,w,r,u,b;
        if(!strchr(line,'\n')||strspn(line,"0123456789 \n")!=strlen(line)||
           sscanf(line,"%llu%llu%llu%llu%llu%llu%llu%llu %c",&p,&a,&t,&x,&w,&r,&u,&b,&extra)!=8||
           !p||b<a||x>0xffffffff||t>0xffffffff||u>0xffffffff)return 1;
        if(done && (p!=target || a<lo || b>hi)) continue;
        U m=a+(b-a)/2;
        if(p!=pid){
            pid=p; first=a; covered=delta=drops=gaps=0;
        }else{
            if(a<last)return 1;
            if(x<prev)drops++;
            if(!prior_ok||m<=mid||m-mid>3000||t<=tick||u<t||x<prev||b-a>50||
               t-tick>m-mid+50||m-mid>t-tick+50)gaps++;
            else { covered+=m-mid; delta+=x-prev; }
        }
        prior_ok=(u>=t && b-a<=50);
        mid=m; last=b; tick=u; prev=x;
    }
    if(ferror(f)||!pid)return 1;
    if(!done && delivery(first,last,counters,&lo,&hi)){
        target=pid;
        done=1;
        rewind(f);
        goto again;
    }
    fclose(f);
    struct timespec now;
    if(clock_gettime(CLOCK_MONOTONIC,&now))return 1;
    U ms=now.tv_sec*1000ULL+now.tv_nsec/1000000;
    if(last>ms)return 1;
    U span=done?hi-lo:last-first;
    if(!prom)printf("{\"inferred\":true,\"completed\":%s",done?"true":"false");
    field("sample_age_seconds",(ms-last)/1000.);
    field("covered_seconds",covered/1000.);
    field("coverage_ratio",span?(double)covered/span:-1);
    field("inferred_graphs_per_second",covered?1000.*delta/covered:-1);
    field("excluded_intervals",gaps);
    field("counter_decreases",drops);
    field("recoveries",-1);
    for(size_t i=0;i<N;i++)field(keys[i],done?(double)counters[i]:-1);
    if(!prom)puts("}");
    return 0;
}
