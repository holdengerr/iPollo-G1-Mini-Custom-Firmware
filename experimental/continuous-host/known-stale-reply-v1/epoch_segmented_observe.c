#define _GNU_SOURCE
#include "sha256.h"
#include <errno.h>
#include <dirent.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

/* Bounded multi-segment journal. The root lock and HEAD bind all segments. */
#ifndef LEDGER_MAX_RECORDS
#define LEDGER_MAX_RECORDS 4096
#endif
#ifndef LEDGER_MAX_BYTES
#define LEDGER_MAX_BYTES 1048576
#endif
#ifndef LEDGER_MAX_TOTAL_RECORDS
#define LEDGER_MAX_TOTAL_RECORDS 16384
#endif
enum { MAX_RECORDS=LEDGER_MAX_RECORDS, MAX_TOTAL_RECORDS=LEDGER_MAX_TOTAL_RECORDS,
       MAX_BYTES=LEDGER_MAX_BYTES, MAX_BODY=512, HEADER=68 };
struct submit { unsigned id, pool; char epoch[33], signature[65]; int response; };
static struct submit submits[MAX_TOTAL_RECORDS];
static char epochs[MAX_TOTAL_RECORDS][33], active[33];
static unsigned epoch_count, submit_count, pool_epoch, next_id=1000, records;
/* O records certify a host-observed ARM word, not hardware or pool drain. */
static unsigned observed_generation;
static unsigned segment_index, segment_records;
static int fd, parent_fd, lock_fd;
static char root[1024];
static char chain_hash[65], prior_chain[65];
/* One-based AVL nodes index the existing exact strings; zero is null. */
struct exact_tree {
    unsigned left[MAX_TOTAL_RECORDS], right[MAX_TOTAL_RECORDS], root;
    uint8_t height[MAX_TOTAL_RECORDS];
};
static struct exact_tree signature_index, epoch_index;

static void fail(const char *why) { fprintf(stderr,"HOLD: %s\n",why); exit(2); }
static bool hexn(const char *s, size_t n) {
    if (!s || strlen(s)!=n) return false;
    for (size_t i=0;i<n;i++) if (!((s[i]>='0'&&s[i]<='9')||(s[i]>='a'&&s[i]<='f'))) return false;
    return true;
}
static unsigned number(const char *s) {
    if (!s || !*s) fail("empty number");
    unsigned long n=0;
    for (;*s;s++) { if (*s<'0'||*s>'9') fail("nondecimal number"); n=n*10+(unsigned)(*s-'0'); if(n>1000000)fail("number range"); }
    return (unsigned)n;
}
static int fields(char *body,char *parts[9]) {
    int n=0; char *save=NULL;
    for(char *p=strtok_r(body,"|",&save);p;p=strtok_r(NULL,"|",&save)) {
        if(n==9) fail("too many fields");
        parts[n++]=p;
    }
    return n;
}
static struct submit *find_submit(unsigned id) {
    if(id<1000u||id-1000u>=submit_count)return NULL;
    struct submit *s=&submits[id-1000u];return s->id==id?s:NULL;
}
static const char *tree_key(unsigned node,bool signatures) {
    return signatures?submits[node-1u].signature:epochs[node-1u];
}
static uint8_t tree_height(const struct exact_tree *t,unsigned node) {
    return node?t->height[node-1u]:0u;
}
static void tree_update(struct exact_tree *t,unsigned node) {
    unsigned i=node-1u;
    uint8_t a=tree_height(t,t->left[i]),b=tree_height(t,t->right[i]);
    t->height[i]=(uint8_t)(1u+(a>b?a:b));
}
static unsigned tree_rotate_left(struct exact_tree *t,unsigned node) {
    unsigned right=t->right[node-1u];
    t->right[node-1u]=t->left[right-1u];t->left[right-1u]=node;
    tree_update(t,node);tree_update(t,right);return right;
}
static unsigned tree_rotate_right(struct exact_tree *t,unsigned node) {
    unsigned left=t->left[node-1u];
    t->left[node-1u]=t->right[left-1u];t->right[left-1u]=node;
    tree_update(t,node);tree_update(t,left);return left;
}
static unsigned tree_insert_at(struct exact_tree *t,unsigned root,unsigned item,bool signatures) {
    if(!root){t->height[item-1u]=1u;return item;}
    int cmp=strcmp(tree_key(item,signatures),tree_key(root,signatures));
    if(!cmp)fail(signatures?"duplicate proof":"epoch collision");
    unsigned i=root-1u;
    if(cmp<0)t->left[i]=tree_insert_at(t,t->left[i],item,signatures);
    else t->right[i]=tree_insert_at(t,t->right[i],item,signatures);
    tree_update(t,root);
    int balance=(int)tree_height(t,t->left[i])-(int)tree_height(t,t->right[i]);
    if(balance>1){
        if(strcmp(tree_key(item,signatures),tree_key(t->left[i],signatures))>0)
            t->left[i]=tree_rotate_left(t,t->left[i]);
        return tree_rotate_right(t,root);
    }
    if(balance< -1){
        if(strcmp(tree_key(item,signatures),tree_key(t->right[i],signatures))<0)
            t->right[i]=tree_rotate_right(t,t->right[i]);
        return tree_rotate_left(t,root);
    }
    return root;
}
static bool tree_has(const struct exact_tree *t,const char *key,bool signatures) {
    unsigned node=t->root;
    while(node){
        int cmp=strcmp(key,tree_key(node,signatures));
        if(!cmp)return true;
        node=cmp<0?t->left[node-1u]:t->right[node-1u];
    }
    return false;
}
static void tree_add(struct exact_tree *t,unsigned item,bool signatures) {
    t->root=tree_insert_at(t,t->root,item,signatures);
}
static void apply(char *body,bool commit) {
    char *p[9]; int n=fields(body,p);
    if(n<2 || strlen(p[0])!=1) fail("record shape");
    switch(p[0][0]) {
    case 'E': {
        if(n!=5||!hexn(p[1],32)||!hexn(p[2],64)||!hexn(p[3],64))fail("epoch shape");
        unsigned pe=number(p[4]); if(pe<=pool_epoch||epoch_count==MAX_TOTAL_RECORDS)fail("epoch order");
        if(epoch_count>1u&&!observed_generation)fail("previous epoch unobserved");
        if(tree_has(&epoch_index,p[1],false))fail("epoch collision");
        if(commit){strcpy(epochs[epoch_count],p[1]);tree_add(&epoch_index,epoch_count+1u,false);
                   ++epoch_count;strcpy(active,p[1]);pool_epoch=pe;observed_generation=0;} break;
    }
    case 'P': {
        if(n!=3||strcmp(p[1],active)||observed_generation)fail("retired pool actor");
        unsigned pe=number(p[2]); if(pe<=pool_epoch)fail("pool epoch order"); if(commit)pool_epoch=pe; break;
    }
    case 'S': {
        if(n!=8||strcmp(p[1],active)||observed_generation||!hexn(p[5],64)||!hexn(p[6],64)||!hexn(p[7],64))fail("submit shape");
        unsigned id=number(p[2]),gen=number(p[3]),pe=number(p[4]);
        if(id!=next_id||!gen||gen>65535||pe!=pool_epoch||submit_count==MAX_TOTAL_RECORDS)fail("submit order");
        if(tree_has(&signature_index,p[7],true))fail("duplicate proof");
        if(commit){struct submit *s=&submits[submit_count];s->id=id;s->pool=pe;s->response=-1;
                   strcpy(s->epoch,p[1]);strcpy(s->signature,p[7]);
                   tree_add(&signature_index,submit_count+1u,true);++submit_count;++next_id;}break;
    }
    case 'R': {
        if(n!=4||strcmp(p[1],active)||observed_generation||
           (strcmp(p[3],"A")&&strcmp(p[3],"F")))fail("reply shape");
        struct submit *s=find_submit(number(p[2]));
        if(!s||strcmp(s->epoch,active)||s->pool!=pool_epoch||s->response!=-1)fail("stale reply");
        if(commit)s->response=p[3][0]=='A';
        break;
    }
    case 'O': {
        if(n!=6||strcmp(p[1],active)||!hexn(p[3],8)||observed_generation||
           epoch_count<2u)
            fail("observation shape");
        unsigned gen=number(p[2]),next=number(p[4]),pe=number(p[5]);
        unsigned long word=strtoul(p[3],NULL,16);
        bool valid_word=gen<=255u?
            ((word&0xffff0000ul)==0x4dc10000ul&&
             (word&0xfful)==gen&&(word&0xfc00ul)==0):
            word==0x4dc10000ul+gen;
        if(!gen||gen>65535u||!valid_word||next!=next_id||pe!=pool_epoch)
            fail("observation mismatch");
        for(unsigned i=0;i<submit_count;i++)
            if(submits[i].response<0)fail("unresolved delivery");
        if(commit)observed_generation=gen;
        break;
    }
    default: fail("unknown record");
    }
    if(commit)records++;
}
static void exact_read(int file,void *dst,size_t n) {
    unsigned char *p=dst;while(n){ssize_t r=read(file,p,n);if(r<=0)fail("journal read");p+=r;n-=(size_t)r;}
}
static void recover(void) {
    struct stat st;if(fstat(fd,&st)||st.st_size>MAX_BYTES)fail("journal size");
    off_t size=st.st_size,at=0; segment_records=0;
    while(at<size){
        if(size-at<HEADER)fail("torn record header");
        unsigned char head[HEADER];exact_read(fd,head,HEADER);
        unsigned len=((unsigned)head[0]<<24)|((unsigned)head[1]<<16)|((unsigned)head[2]<<8)|head[3];
        if(len<2||len>MAX_BODY)fail("record length");
        if(size-at-HEADER<(off_t)len)fail("torn record body");
        char body[MAX_BODY+1],digest[65];exact_read(fd,body,len);body[len]=0;
        if(memchr(body,0,len))fail("embedded nul");
        g22_sha256(body,len,digest);
        if(memcmp(head+4,digest,64))fail("record checksum");
        apply(body,true);if(++segment_records>MAX_RECORDS||records>MAX_TOTAL_RECORDS)fail("record cap");at+=(off_t)HEADER+len;
    }
}
static void write_all(const void *data,size_t len){const char*p=data;while(len){ssize_t n=write(fd,p,len);if(n<=0)fail("journal write");p+=n;len-=(size_t)n;}}
static void name_for(unsigned index,char *name,size_t capacity) {
    if(index>=1000000u||snprintf(name,capacity,"segment.%06u",index)<0)fail("segment name");
}
static void digest_file(int file,char out[65]) {
    struct stat st;if(fstat(file,&st)||!S_ISREG(st.st_mode)||st.st_size<0||st.st_size>MAX_BYTES||
       (st.st_mode&077)||st.st_uid!=geteuid()||st.st_nlink!=1)fail("segment integrity");
    size_t len=(size_t)st.st_size;
    unsigned char *bytes=malloc(len?len:1);if(!bytes)fail("digest allocation");
    if(lseek(file,0,SEEK_SET)<0)fail("digest seek");
    exact_read(file,bytes,len);g22_sha256(bytes,len,out);free(bytes);
}
static void chain_step(const char prior[65],unsigned index,const char segment[65],char out[65]) {
    char message[150];int n=snprintf(message,sizeof(message),"%06u|%s|%s",index,prior,segment);
    if(n<0||(size_t)n>=sizeof(message))fail("chain format");
    g22_sha256(message,(size_t)n,out);
}
static void segment_open(unsigned index,bool create) {
    char name[32];name_for(index,name,sizeof(name));
    fd=openat(parent_fd,name,O_RDWR|O_NOFOLLOW|(create?(O_CREAT|O_EXCL):0),0600);
    if(fd<0)fail(create?"segment create":"missing segment");
    struct stat st;if(fstat(fd,&st)||!S_ISREG(st.st_mode)||(st.st_mode&077)||
                     st.st_uid!=geteuid()||st.st_nlink!=1)fail("segment permissions");
    segment_index=index;
}
static void root_entries(unsigned last,bool provision) {
    DIR *d=fdopendir(dup(parent_fd));if(!d)fail("root scan");
    struct dirent *entry;unsigned found=0;
    while((entry=readdir(d))) {
        const char *n=entry->d_name;
        if(!strcmp(n,".")||!strcmp(n,".."))continue;
        if(provision)fail("provision root not empty");
        if(!strcmp(n,"root.lock")||!strcmp(n,"HEAD"))continue;
        unsigned i;char exact[32];
        if(sscanf(n,"segment.%u",&i)!=1||i>last)fail("unexpected root entry");
        name_for(i,exact,sizeof(exact));if(strcmp(n,exact))fail("ambiguous segment name");
        ++found;
    }
    closedir(d);
    if(!provision&&found!=last+1u)fail("missing or duplicate segment");
}
static void head_commit(void) {
    char segment[65],next[65],body[128];digest_file(fd,segment);
    chain_step(prior_chain,segment_index,segment,next);
    int n=snprintf(body,sizeof(body),"G22SEG1|%u|%s\n",segment_index,next);
    if(n<0||(size_t)n>=sizeof(body))fail("head format");
    int temp=openat(parent_fd,"HEAD.tmp",O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW,0600);
    if(temp<0)fail("head temporary state");
    int oldfd=fd;fd=temp;write_all(body,(size_t)n);fd=oldfd;
    if(fsync(temp)||close(temp)||renameat(parent_fd,"HEAD.tmp",parent_fd,"HEAD")||fsync(parent_fd))
        fail("head commit");
    strcpy(chain_hash,next);
}
static void rollover(void) {
    if(segment_index+1u>=MAX_TOTAL_RECORDS/MAX_RECORDS)fail("segment cap");
    strcpy(prior_chain,chain_hash);
    close(fd);segment_open(segment_index+1u,true);segment_records=0;
    if(fsync(fd)||fsync(parent_fd))fail("segment creation sync");
}
static void append(const char *body) {
    size_t len=strlen(body);struct stat st;
    if(len<2||len>MAX_BODY||fstat(fd,&st)||records>=MAX_TOTAL_RECORDS||
       HEADER+(off_t)len>MAX_BYTES)fail("journal full");
    char scratch[MAX_BODY+1];strcpy(scratch,body);
    /* Validate without mutating AVL links or global replay state. */
    apply(scratch,false);
    if(segment_records>=MAX_RECORDS||st.st_size+HEADER+(off_t)len>MAX_BYTES)rollover();
    char digest[65];g22_sha256(body,len,digest);unsigned char head[HEADER];
    head[0]=(unsigned char)(len>>24);head[1]=(unsigned char)(len>>16);head[2]=(unsigned char)(len>>8);head[3]=(unsigned char)len;
    memcpy(head+4,digest,64);if(lseek(fd,0,SEEK_END)<0)fail("journal seek");
    write_all(head,HEADER);write_all(body,len);if(fsync(fd))fail("journal sync");
    strcpy(scratch,body);apply(scratch,true);++segment_records;head_commit();
}
static void open_chain(const char *path,bool provision) {
    if(!path||path[0]!='/'||strlen(path)>=sizeof(root))fail("absolute root path required");
    strcpy(root,path);
    parent_fd=open(root,O_RDONLY|O_DIRECTORY|O_NOFOLLOW);if(parent_fd<0)fail("root directory");
    struct stat ps;if(fstat(parent_fd,&ps)||!S_ISDIR(ps.st_mode)||(ps.st_mode&077)||
                      ps.st_uid!=geteuid())fail("root permissions");
    if(provision)root_entries(0,true);
    lock_fd=openat(parent_fd,"root.lock",O_RDWR|O_NOFOLLOW|
                   (provision?(O_CREAT|O_EXCL):0),0600);
    if(lock_fd<0)fail(provision?"root already provisioned":"root lock missing");
    if(flock(lock_fd,LOCK_EX))fail("root lock");
    struct stat ls;if(fstat(lock_fd,&ls)||!S_ISREG(ls.st_mode)||(ls.st_mode&077)||
                      ls.st_uid!=geteuid()||ls.st_nlink!=1)fail("root lock permissions");
    memset(chain_hash,'0',64);chain_hash[64]=0;
    if(provision) {
        segment_open(0,true);strcpy(prior_chain,chain_hash);
        if(fsync(fd)||fsync(parent_fd))fail("root provision sync");
        return;
    }
    int head=openat(parent_fd,"HEAD",O_RDONLY|O_NOFOLLOW);
    if(head<0)fail("head missing");
    struct stat hs;if(fstat(head,&hs)||!S_ISREG(hs.st_mode)||hs.st_size<75||hs.st_size>127||
                      (hs.st_mode&077)||hs.st_uid!=geteuid()||hs.st_nlink!=1)fail("head integrity");
    char content[128],wanted[65];exact_read(head,content,(size_t)hs.st_size);
    content[hs.st_size]=0;close(head);
    unsigned last;int used=0;
    if(sscanf(content,"G22SEG1|%u|%64[0-9a-f]%n",&last,wanted,&used)!=2||
       !hexn(wanted,64)||content[used]!='\n'||content[used+1]!=0||
       last>=MAX_TOTAL_RECORDS/MAX_RECORDS)fail("head shape");
    char canonical[128];
    int cn=snprintf(canonical,sizeof(canonical),"G22SEG1|%u|%s\n",last,wanted);
    if(cn<0||(size_t)cn>=sizeof(canonical)||strcmp(content,canonical))fail("ambiguous head");
    root_entries(last,false);
    for(unsigned i=0;i<=last;i++) {
        strcpy(prior_chain,chain_hash);segment_open(i,false);
        if(lseek(fd,0,SEEK_SET)<0)fail("segment seek");
        recover();if(!segment_records)fail("empty segment");
        char digest[65],next[65];digest_file(fd,digest);
        chain_step(prior_chain,i,digest,next);strcpy(chain_hash,next);
        if(i!=last)close(fd);
    }
    if(strcmp(chain_hash,wanted)||records==0)fail("head or segment mismatch");
}
int main(int argc,char **argv) {
    if(argc<3)fail("usage: epoch-ledger PATH provision|status|begin|pool|reserve|reply ...");
    const char *op=argv[2];
    if(!strcmp(op,"provision")){
        if(argc!=7||!hexn(argv[3],32)||!hexn(argv[4],64)||!hexn(argv[5],64)||number(argv[6])==0)
            fail("invalid provision identity");
    }
    open_chain(argv[1],!strcmp(op,"provision"));char body[MAX_BODY+1];
    unsigned pending=0;for(unsigned i=0;i<submit_count;i++)pending+=submits[i].response<0;
    if(!strcmp(op,"status")&&argc==3){
        printf("active=%s pool=%u next=%u pending=%u records=%u segments=%u arm_observed=%u\n",
               active,pool_epoch,next_id,pending,records,segment_index+1u,
               observed_generation);return 0;}
    if(pending&&strcmp(op,"reply"))fail("unresolved delivery requires explicit reply");
    if((!strcmp(op,"begin")||!strcmp(op,"provision"))&&argc==7){if(!hexn(argv[3],32)||!hexn(argv[4],64)||!hexn(argv[5],64))fail("begin pins");
        snprintf(body,sizeof(body),"E|%s|%s|%s|%u",argv[3],argv[4],argv[5],number(argv[6]));}
    else if(!strcmp(op,"pool")&&argc==5){if(!hexn(argv[3],32))fail("pool epoch ID");snprintf(body,sizeof(body),"P|%s|%u",argv[3],number(argv[4]));}
    else if(!strcmp(op,"reserve")&&argc==10){if(!hexn(argv[3],32)||!hexn(argv[7],64)||!hexn(argv[8],64)||!hexn(argv[9],64))fail("reserve pins");
        snprintf(body,sizeof(body),"S|%s|%u|%u|%u|%s|%s|%s",argv[3],next_id,number(argv[4]),number(argv[5]),argv[7],argv[8],argv[9]);
        /* argv[6] is the caller's exact-work assertion token. */
        if(strcmp(argv[6],"exact-verified"))fail("proof not exact verified");}
    else if(!strcmp(op,"reply")&&argc==6){if(!hexn(argv[3],32))fail("reply epoch ID");
        if(strcmp(argv[5],"ok-null")&&strcmp(argv[5],"false-null")&&
           strcmp(argv[5],"stale-32503"))fail("ambiguous reply shape");
        snprintf(body,sizeof(body),"R|%s|%u|%s",argv[3],number(argv[4]),!strcmp(argv[5],"ok-null")?"A":"F");}
    else if(!strcmp(op,"observe")&&argc==6){
        if(!hexn(argv[3],32)||!hexn(argv[5],8))fail("observation argument");
        snprintf(body,sizeof(body),"O|%s|%u|%s|%u|%u",argv[3],number(argv[4]),
                 argv[5],next_id,pool_epoch);}
    else fail("command shape");
    append(body);if(!strcmp(op,"reserve"))printf("submit_id=%u\n",next_id-1);else puts("ok");
    return 0;
}
