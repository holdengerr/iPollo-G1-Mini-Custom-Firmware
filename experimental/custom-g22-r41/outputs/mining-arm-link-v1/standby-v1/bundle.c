#define _GNU_SOURCE
#include "bundle.h"
#include <fcntl.h>
#include <errno.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <string.h>

const char *const part_names[PARTS]={"Mini-G22.bin","Mini-G22.txt",
    "Mini-G22-Loader.bin","Mini-G22-Loader.txt","custom-miner-profile.json","host","settings"};
struct bundle {
    size_t length;
    char path[4096], proposals[4096], approval[4096];
    struct bytes part[PARTS];
    unsigned char payload[];
};
struct bytes bundle_get(const struct bundle *b,enum part part) {
    if (!b || (unsigned)part>=PARTS) return (struct bytes){0};
    return b->part[part];
}
static bool equal_file(int dir,const char *name,struct bytes ref) {
    int fd=openat(dir,name,O_RDONLY|O_NOFOLLOW|O_CLOEXEC|O_NONBLOCK);
    if (fd<0) return false;
    struct stat st,after;
    bool ok=!fstat(fd,&st) && S_ISREG(st.st_mode) && st.st_nlink==1 &&
        st.st_uid==geteuid() && ((!strcmp(name,"pool.approved") || !strcmp(name,"host.approved")) ? (st.st_mode&07777)==0400 : !(st.st_mode&0077)) && st.st_size==(off_t)ref.size;
    unsigned char block[4096];
    for (size_t off=0;ok && off<ref.size;) {
        size_t n=ref.size-off;
        if (n>sizeof block) n=sizeof block;
        ok=read(fd,block,n)==(ssize_t)n && !memcmp(block,ref.data+off,n);
        off+=n;
    }
    ok=ok && read(fd,block,1)==0 && !fstatat(dir,name,&after,AT_SYMLINK_NOFOLLOW) &&
        st.st_dev==after.st_dev && st.st_ino==after.st_ino &&
        st.st_ctim.tv_sec==after.st_ctim.tv_sec && st.st_ctim.tv_nsec==after.st_ctim.tv_nsec;
    explicit_bzero(block,sizeof block);
    return close(fd)==0 && ok;
}
static bool match_dir(const struct bundle *b,const char *path,bool pending) {
    int dir=open(path,O_DIRECTORY|O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
    if (dir<0) return false;
    struct stat st,last;
    bool ok=!fstat(dir,&st) && st.st_uid==geteuid() && (st.st_mode&0777)==0700;
    if (path==b->approval) ok=ok && equal_file(dir,"pool.approved",b->part[SETTINGS]) &&
        equal_file(dir,"host.approved",b->part[HOST]);
    else if (pending) {
        struct stat tmp;
        ok=ok && fstatat(dir,".pool-new",&tmp,AT_SYMLINK_NOFOLLOW)<0 && errno==ENOENT &&
            equal_file(dir,"pool.pending",b->part[SETTINGS]);
    } else {
        for (int i=0;ok && i<PARTS;i++) {
            if (i==SETTINGS && *b->proposals) continue;
            ok=equal_file(dir,part_names[i],b->part[i]);
        }
    }
    ok=ok && !lstat(path,&last) && st.st_ino==last.st_ino && st.st_dev==last.st_dev &&
        st.st_ctim.tv_sec==last.st_ctim.tv_sec && st.st_ctim.tv_nsec==last.st_ctim.tv_nsec;
    return close(dir)==0 && ok;
}
bool bundle_matches(const struct bundle *b) {
    return b && match_dir(b,b->path,false) &&
        (!*b->proposals || (match_dir(b,b->proposals,true) && match_dir(b,b->approval,false)));
}
struct bundle *bundle_capture(const char *path,const struct bytes approved[PARTS]) {
    return bundle_capture_from(path,NULL,NULL,approved);
}
struct bundle *bundle_capture_from(const char *path,const char *proposals,const char *approval,const struct bytes approved[PARTS]) {
    if (!!approval!=!!proposals || (approval && (*approval!='/' || strlen(approval)>=4096))) return NULL;
    if (proposals && (*proposals!='/' || strlen(proposals)>=4096)) return NULL;
    if (!path || path[0]!='/' || strlen(path)>=4096 || !approved) return NULL;
    size_t size=sizeof(struct bundle);
    for (int i=0;i<PARTS;i++) {
        if (!approved[i].data || !approved[i].size || approved[i].size>1024*1024) return NULL;
        size+=approved[i].size;
    }
    struct bundle *b=mmap(NULL,size,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
    if (b==MAP_FAILED) return NULL;
    b->length=size;
    strcpy(b->path,path);
    if (approval) strcpy(b->approval,approval);
    if (proposals) strcpy(b->proposals,proposals);
    unsigned char *p=b->payload;
    for (int i=0;i<PARTS;i++) {
        memcpy(p,approved[i].data,approved[i].size);
        b->part[i]=(struct bytes){p,approved[i].size};
        p+=approved[i].size;
    }
    if (mprotect(b,size,PROT_READ) || !bundle_matches(b)) {
        munmap(b,size);
        return NULL;
    }
    return b;
}
void bundle_free(struct bundle *b) {
    if (b) munmap(b,b->length);
}
