#ifndef G1_SHA256_LOCAL_H
#define G1_SHA256_LOCAL_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>
static uint32_t g1_rotr(uint32_t x, unsigned n) { return (x >> n) | (x << (32 - n)); }
static void g1_sha256(const unsigned char *p, size_t n, char out[65]) {
  static const uint32_t k[64] = {
    0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
    0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
    0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
    0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
    0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
    0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
    0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
    0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2
  };
  uint32_t h[8] = {0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
  size_t total = ((n + 9 + 63) / 64) * 64;
  for (size_t base = 0; base < total; base += 64) {
    unsigned char b[64] = {0}; uint32_t w[64];
    for (unsigned j = 0; j < 64; j++) {
      size_t at = base + j;
      if (at < n) b[j] = p[at];
      else if (at == n) b[j] = 0x80;
      else if (at >= total - 8) b[j] = (unsigned char)(((uint64_t)n * 8) >> ((total - 1 - at) * 8));
    }
    for (unsigned j = 0; j < 16; j++) w[j] = ((uint32_t)b[4*j]<<24)|((uint32_t)b[4*j+1]<<16)|((uint32_t)b[4*j+2]<<8)|b[4*j+3];
    for (unsigned j = 16; j < 64; j++) {
      uint32_t x=w[j-15], y=w[j-2];
      w[j]=(g1_rotr(y,17)^g1_rotr(y,19)^(y>>10))+w[j-7]+(g1_rotr(x,7)^g1_rotr(x,18)^(x>>3))+w[j-16];
    }
    uint32_t a=h[0],c=h[2],d=h[3],e=h[4],f=h[5],g=h[6],q=h[7],z=h[1];
    for (unsigned j=0;j<64;j++) {
      uint32_t t1=q+(g1_rotr(e,6)^g1_rotr(e,11)^g1_rotr(e,25))+((e&f)^(~e&g))+k[j]+w[j];
      uint32_t t2=(g1_rotr(a,2)^g1_rotr(a,13)^g1_rotr(a,22))+((a&z)^(a&c)^(z&c));
      q=g;g=f;f=e;e=d+t1;d=c;c=z;z=a;a=t1+t2;
    }
    h[0]+=a;h[1]+=z;h[2]+=c;h[3]+=d;h[4]+=e;h[5]+=f;h[6]+=g;h[7]+=q;
  }
  static const char hex[]="0123456789abcdef";
  for (unsigned i=0;i<8;i++) for (unsigned j=0;j<8;j++) out[8*i+j]=hex[(h[i]>>(28-4*j))&15];
  out[64]=0;
}
#endif
