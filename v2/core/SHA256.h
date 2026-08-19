#pragma once
// Minimal SHA-256 (public domain, FIPS 180-4).
// No external dependencies — header-only.

#include <cstdint>
#include <cstring>
#include <array>

namespace hft::sha256 {

using Digest = std::array<uint8_t, 32>;

namespace detail {
static constexpr uint32_t K[64] = {
    0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
    0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
    0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
    0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
    0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
    0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
    0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
    0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2
};
static constexpr uint32_t H0[8] = {
    0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19
};
inline uint32_t rotr(uint32_t x,int n){return(x>>n)|(x<<(32-n));}
inline uint32_t Ch (uint32_t x,uint32_t y,uint32_t z){return(x&y)^(~x&z);}
inline uint32_t Maj(uint32_t x,uint32_t y,uint32_t z){return(x&y)^(x&z)^(y&z);}
inline uint32_t S0 (uint32_t x){return rotr(x,2)^rotr(x,13)^rotr(x,22);}
inline uint32_t S1 (uint32_t x){return rotr(x,6)^rotr(x,11)^rotr(x,25);}
inline uint32_t s0 (uint32_t x){return rotr(x,7)^rotr(x,18)^(x>>3);}
inline uint32_t s1 (uint32_t x){return rotr(x,17)^rotr(x,19)^(x>>10);}
} // namespace detail

struct Context {
    uint32_t state[8];
    uint64_t count{0};
    uint8_t  buf[64]{};
    uint32_t buf_len{0};
};

inline void Init(Context& c) {
    std::memcpy(c.state, detail::H0, 32);
    c.count = c.buf_len = 0;
}

inline void ProcessBlock(uint32_t s[8], const uint8_t b[64]) {
    using namespace detail;
    uint32_t W[64];
    for(int i=0;i<16;++i)
        W[i]=(uint32_t(b[i*4])<<24)|(uint32_t(b[i*4+1])<<16)|(uint32_t(b[i*4+2])<<8)|b[i*4+3];
    for(int i=16;i<64;++i) W[i]=s1(W[i-2])+W[i-7]+s0(W[i-15])+W[i-16];
    uint32_t a=s[0],b2=s[1],c2=s[2],d=s[3],e=s[4],f=s[5],g=s[6],h=s[7];
    for(int i=0;i<64;++i){
        uint32_t T1=h+S1(e)+Ch(e,f,g)+K[i]+W[i], T2=S0(a)+Maj(a,b2,c2);
        h=g;g=f;f=e;e=d+T1;d=c2;c2=b2;b2=a;a=T1+T2;
    }
    s[0]+=a;s[1]+=b2;s[2]+=c2;s[3]+=d;s[4]+=e;s[5]+=f;s[6]+=g;s[7]+=h;
}

inline void Update(Context& c, const void* data, std::size_t len) {
    const uint8_t* p=static_cast<const uint8_t*>(data);
    c.count+=len;
    while(len>0){
        uint32_t space=64-c.buf_len, copy=(len<space)?uint32_t(len):space;
        std::memcpy(c.buf+c.buf_len,p,copy);
        c.buf_len+=copy; p+=copy; len-=copy;
        if(c.buf_len==64){ProcessBlock(c.state,c.buf);c.buf_len=0;}
    }
}

inline Digest Final(Context& c) {
    uint64_t bits=c.count*8;
    uint8_t pad=0x80; Update(c,&pad,1);
    uint8_t zero=0;
    while(c.buf_len!=56) Update(c,&zero,1);
    for(int i=7;i>=0;--i){uint8_t b=uint8_t(bits>>(i*8)); Update(c,&b,1);}
    Digest d;
    for(int i=0;i<8;++i){d[i*4]=uint8_t(c.state[i]>>24);d[i*4+1]=uint8_t(c.state[i]>>16);
                          d[i*4+2]=uint8_t(c.state[i]>>8);d[i*4+3]=uint8_t(c.state[i]);}
    return d;
}

// Hash arbitrary bytes.
inline Digest Hash(const void* data, std::size_t len) {
    Context c; Init(c); Update(c,data,len); return Final(c);
}

// Chain two digests: SHA256(a || b). Used to build hash chains.
inline Digest Chain(const Digest& a, const Digest& b) {
    Context c; Init(c); Update(c,a.data(),32); Update(c,b.data(),32); return Final(c);
}

// Hex-encode a digest for logging/printing.
inline std::array<char,65> ToHex(const Digest& d) {
    static constexpr char H[]="0123456789abcdef";
    std::array<char,65> out{}; out[64]='\0';
    for(int i=0;i<32;++i){out[i*2]=H[d[i]>>4]; out[i*2+1]=H[d[i]&0xf];}
    return out;
}

} // namespace hft::sha256
