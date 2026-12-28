#define _GNU_SOURCE
#include "pool_settings.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef G1_PROPOSALS
#define G1_PROPOSALS "/etc/g1m/proposals"
#endif

static int digit(unsigned char c) {
    if (c>='0' && c<='9') return c-'0';
    if (c>='A' && c<='F') return c-'A'+10;
    if (c>='a' && c<='f') return c-'a'+10;
    return -1;
}
static bool decode(char *s) {
    char *w=s;
    while (*s) {
        unsigned char c=*s++;
        if (c=='+') c=' ';
        else if (c=='%') {
            int a=digit(*s);
            if (a<0 || digit(s[1])<0) return false;
            c=a*16+digit(s[1]);
            s+=2;
        }
        if (c<32 || c>126) return false;
        *w++=c;
    }
    *w=0;
    return true;
}

static bool encode(char *body,unsigned char out[560],size_t *size) {
    const char *keys[]={"action","coin","url","user","password","restart"};
    char *v[6]={0},*pair;
    while ((pair=strsep(&body,"&"))) {
        char *key=strsep(&pair,"=");
        unsigned i=0;
        while (i<6 && strcmp(key,keys[i])) ++i;
        if (i==6 || v[i] || !pair || !decode(pair)) return false;
        v[i]=pair;
    }
    if (!v[0] || strcmp(v[0],"propose_pool") || (v[1] && strcmp(v[1],"grin")) ||
        !v[2] || !v[3] || !v[4] || (v[5] && strcmp(v[5],"0") && strcmp(v[5],"1"))) return false;
    char *host=strstr(v[2],"://");
    if (!host) return false;
    *host=0;
    if (strcmp(v[2],"stratum+tcp") && strcmp(v[2],"stratum") && strcmp(v[2],"tcp")) return false;
    host+=3;
    char *port;
    if (*host=='[') {
        port=strchr(++host,']');
        if (!port || port[1]!=':') return false;
        *port=0;
        if (!strchr(host,':')) return false;
        port+=2;
    } else {
        port=strchr(host,':');
        if (!port) return false;
        *port++=0;
    }
    const char *fields[]={"g1-pool-v1",host,port,v[3],v[4],"g1-native"};
    *size=0;
    for (unsigned i=0;i<6;i++) {
        size_t n=strlen(fields[i])+1;
        if (n>560-*size) return false;
        memcpy(out+*size,fields[i],n);
        *size+=n;
    }
    struct pool_settings cfg;
    return pool_settings_read((struct bytes){out,*size},&cfg);
}

int main(void) {
    char body[2049];
    unsigned char data[560];
    const char *length=getenv("CONTENT_LENGTH");
    if (!length || *length=='0') return 1;
    size_t n=0,size;
    for (;*length;length++) {
        if (*length<'0' || *length>'9') return 1;
        n=n*10+(*length-'0');
        if (n>=sizeof body) return 1;
    }
    if (!n || fread(body,1,n,stdin)!=n || memchr(body,0,n)) return 1;
    body[n]=0;
    if (!encode(body,data,&size)) return 1;
    int dir=open(G1_PROPOSALS,O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC|O_RDONLY);
    struct stat st;
    if (dir<0 || fstat(dir,&st) || st.st_uid!=geteuid() || (st.st_mode&0777)!=0700) return 1;
    /* One pending review. Never overwrite a proposal, staging or active input. */
    int fd=openat(dir,".pool-new",O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC,0600);
    if (fd<0) return 1;
    bool ok=write(fd,data,size)==(ssize_t)size && !fsync(fd);
    if (close(fd)) ok=false;
    if (ok) ok=!linkat(dir,".pool-new",dir,"pool.pending",0);
    if (unlinkat(dir,".pool-new",0) || fsync(dir)) ok=false;
    return ok?0:1;
}
