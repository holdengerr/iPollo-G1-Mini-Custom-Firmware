#define _GNU_SOURCE
#include "sd_layout.h"

#define ROM "/dev/root /rom squashfs ro 0 0\n"
#define UPPER "/dev/loop0 /overlay ext4 rw 0 0\n"
#define ROOT(mode) "overlay / overlay " mode ",lowerdir=/,upperdir=/overlay/upper,workdir=/overlay/work 0 0\n"

static bool matches(const char *text, bool expected)
{
    FILE *f=fmemopen((void *)text,strlen(text),"r");
    if (!f) return false;
    bool result=g1_sd_mounts(f);
    return !fclose(f) && result==expected;
}

int main(int argc,char **argv)
{
    if (argc==2 && !strcmp(argv[1],"--mounts")) return g1_sd_mounts(stdin)?0:1;
    char valid[]="root=PARTUUID=test -- root=other";
    char late[]="console=serial -- root=PARTUUID=test";
    char duplicate[]="root=PARTUUID=test root=PARTUUID=test";
    return !(argc==1 && g1_sd_cmdline(valid,"test") &&
        !g1_sd_cmdline(late,"test") && !g1_sd_cmdline(duplicate,"test") &&
        matches(ROM "/dev/loop0 /overlay f2fs rw 0 0\n" ROOT("rw"),false) &&
        matches(ROM UPPER ROOT("rw"),true) && matches(ROM UPPER ROOT("ro"),false) &&
        matches(ROM "/dev/mtdblock1 /overlay jffs2 rw 0 0\n" ROOT("rw"),false));
}
