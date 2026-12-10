#define _GNU_SOURCE
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define main ledger_program_main
#include "epoch_segmented_index.c"
#undef main

static void three(const char *a,const char *b,const char *c) {
    memset(&signature_index,0,sizeof(signature_index));
    strcpy(submits[0].signature,a);strcpy(submits[1].signature,b);
    strcpy(submits[2].signature,c);
    tree_add(&signature_index,1u,true);
    tree_add(&signature_index,2u,true);
    tree_add(&signature_index,3u,true);
    assert(tree_height(&signature_index,signature_index.root)==2u);
    assert(tree_has(&signature_index,a,true)&&tree_has(&signature_index,b,true)&&
           tree_has(&signature_index,c,true)&&!tree_has(&signature_index,"missing",true));
}

int main(void) {
    three("3","2","1"); /* LL */
    three("1","2","3"); /* RR */
    three("3","1","2"); /* LR */
    three("1","3","2"); /* RL */
    memset(&signature_index,0,sizeof(signature_index));
    for(unsigned i=0;i<1024u;i++) {
        unsigned value=(i*137u)%1024u;
        snprintf(submits[i].signature,sizeof(submits[i].signature),"%064x",value);
        tree_add(&signature_index,i+1u,true);
    }
    assert(tree_height(&signature_index,signature_index.root)<=15u);
    for(unsigned i=0;i<1024u;i++) {
        char key[65];snprintf(key,sizeof(key),"%064x",i);
        assert(tree_has(&signature_index,key,true));
    }
    assert(!tree_has(&signature_index,"ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff",true));
    puts("AVL_EXACT_INDEX_PASS four rotations, 1024 mixed insertions, full-key lookups");
    return 0;
}
