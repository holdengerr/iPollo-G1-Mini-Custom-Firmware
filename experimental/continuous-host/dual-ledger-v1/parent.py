"""Transform only a staged campaign-run-parent-v1/record.c translation unit."""
from hashlib import sha256


def apply(s: str) -> str:
    if sha256(s.encode()).hexdigest() != "696c50371872af3daf81a40e9d67cc80e423479522029fc5dc20b13ffa8a6ce9":
        raise ValueError("unexpected parent source")
    start=s.index("static bool header(")
    s=s[:start]+"""static uint32_t ledger_crc(const unsigned char *b,unsigned n)
{
    uint32_t crc=UINT32_MAX;
    for (unsigned j=0;j<n;j++) {
        crc^=b[j];
        for (unsigned k=0;k<8;k++) crc=(crc>>1)^((crc&1)?0xedb88320u:0);
    }
    return ~crc;
}

"""+s[start:]
    s=s.replace("char buf[513];\n    size_t n=size<512?size:512;",
                "char buf[2049];\n    size_t n=size<2048?size:2048;")
    start=s.index('        if (n<24')
    end=s.index('    }\n    buf[n]=0;',start)
    s=s[:start]+"""        if (n<24 || memcmp(b,"G1PL0002",8) || be(b+8)!=128 ||
            be(b+20)!=ledger_crc(b,20)) return false;
        h->rows=be(b+12);
        if (h->rows>128 || size!=24+512*h->rows) return false;
        uint32_t tail=0;
        for (unsigned j=0;j<h->rows;j++) {
            unsigned char r[512];
            if (pread(fd,r,sizeof r,24+512*j)!=(ssize_t)sizeof r ||
                be(r)!=j+1 || be(r+4)!=tail || r[506]!=1 ||
                be(r+508)!=ledger_crc(r,508)) return false;
            uint32_t matched=be(r+28),observed=r[507];
            if (!matched || matched>observed || observed>240) return false;
            if (!j) h->session=be(r+24);
            if (!h->session || be(r+24)!=h->session) return false;
            tail=be(r+508);
        }
        return tail==be(b+16);
"""+s[end:]
    # Exact numeric prefix from the direct worker. The full body still needs
    # the independent scorer. 78 decimal fields fit in the bounded read.
    return s.replace('    if (i==1 ? !row(&p,"G1C1"', '''    uint64_t scratch[33];
    if (i==1 ? !row(&p,"G1C1"''').replace(
        '!row(&p,"G1L1",8,h->l) || !row(&p,"service",8,h->s)',
        '''!row(&p,"G1L1",8,h->l) || !row(&p,"host_rx",16,scratch) ||
         !row(&p,"host_tx",13,scratch) || !row(&p,"snapshot",33,scratch) ||
         !row(&p,"service",8,h->s)''')
