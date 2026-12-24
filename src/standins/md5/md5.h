// In place of the MD5 that Flycast brings: it is only asked for by its games over the internet, which aren't here
#pragma once

struct MD5_CTX {};

inline void MD5_Init(MD5_CTX*) {}
inline void MD5_Update(MD5_CTX*, const void*, unsigned long) {}
inline void MD5_Final(unsigned char digest[16], MD5_CTX*)
{
  for (int i = 0; i < 16; ++i) digest[i] = 0;
}
