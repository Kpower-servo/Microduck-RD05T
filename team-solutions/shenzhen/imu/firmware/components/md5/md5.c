/// @file  md5.c
/// @brief MD5 摘要实现。
#include "md5.h"

#include <stdint.h>
#include <string.h>

struct md5_ctx
{
    uint32_t lo, hi;
    uint32_t a, b, c, d;
    uint8_t buffer[64];
};

#if defined(__BYTE_ORDER__) && (__BYTE_ORDER__ == __ORDER_BIG_ENDIAN__)
#define MD5_BIG_ENDIAN 1
#elif defined(__BYTE_ORDER__) && (__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__)
#define MD5_LITTLE_ENDIAN 1
#endif

#if defined(MD5_BIG_ENDIAN)
/// @brief 字节序反转 32 位值（大端辅助函数）。
/// @param v  主机字节序的输入值。
/// @return 字节序反转后的值。
static inline uint32_t md5_bswap32(uint32_t v)
{
  return ((v & 0x000000FFu) << 24) |
         ((v & 0x0000FF00u) << 8) |
         ((v & 0x00FF0000u) >> 8) |
         ((v & 0xFF000000u) >> 24);
}
#endif

/// @brief 从未对齐的字节中读取小端序 32 位值。
/// @param p [in] 指向 4 个小端序字节的指针。
/// @return 主机字节序的 32 位值。
static inline uint32_t md5_load_le32(const uint8_t *p)
{
  uint32_t v;
#if defined(MD5_LITTLE_ENDIAN)
  memcpy(&v, p, sizeof(v));
  return v;
#elif defined(MD5_BIG_ENDIAN)
  memcpy(&v, p, sizeof(v));
  v = md5_bswap32(v);
  return v;
#else
  v = (uint32_t)p[0];
  v |= (uint32_t)p[1] << 8;
  v |= (uint32_t)p[2] << 16;
  v |= (uint32_t)p[3] << 24;
  return v;
#endif
}

/// @brief 以小端序字节存储 32 位值。
/// @param p [out] 目标缓冲区，容量须能容纳 4 字节。
/// @param v  主机字节序的待存储值。
static inline void md5_store_le32(uint8_t *p, uint32_t v)
{
#if defined(MD5_LITTLE_ENDIAN)
  memcpy(p, &v, sizeof(v));
#elif defined(MD5_BIG_ENDIAN)
  v = md5_bswap32(v);
  memcpy(p, &v, sizeof(v));
#else
  p[0] = (uint8_t)v;
  p[1] = (uint8_t)(v >> 8);
  p[2] = (uint8_t)(v >> 16);
  p[3] = (uint8_t)(v >> 24);
#endif
}

/*
 * MD5 的基本函数。
 *
 * 对于缺少 AND-NOT 指令的架构，F 和 G 相对 RFC 1321 中的定义做了优化，
 * 与 Colin Plumb 的实现思路一致。
 */
#define F(x, y, z) ((z) ^ ((x) & ((y) ^ (z))))
#define G(x, y, z) ((y) ^ ((z) & ((x) ^ (y))))
#define H(x, y, z) ((x) ^ (y) ^ (z))
#define I(x, y, z) ((y) ^ ((x) | ~(z)))

/*
 * 四轮运算所用的 MD5 变换。
 */
#define STEP(f, a, b, c, d, x, t, s)                         \
  (a) += f((b), (c), (d)) + (x) + (t);                       \
  (a) = (((a) << (s)) | (((a) & 0xffffffff) >> (32 - (s)))); \
  (a) += (b);

/*
 * SET 按小端字节序读取 4 个输入字节。
 * 该方式对未对齐访问和严格别名规则都是安全的。
 */

#define SET(n) (md5_load_le32(ptr + (n) * 4))
#define GET(n) SET(n)

/*
 * 处理一个或多个 64 字节数据块，但不会更新位计数器。
 * 对对齐没有要求。
 */
/// @brief 处理一个或多个 64 字节的 MD5 数据块。
/// @param ctx_buf [in,out] MD5 上下文结构。
/// @param data [in] 待处理的输入数据块。
/// @param size 输入数据块的总字节数。
/// @return 指向最后一个已消费字节之后的指针。
static const void *_md5_body(void *ctx_buf, const void *data, size_t size)
{
  struct md5_ctx *ctx = (struct md5_ctx *)ctx_buf;
  const uint8_t *ptr;
  uint32_t a, b, c, d;
  uint32_t saved_a, saved_b, saved_c, saved_d;

  ptr = (const uint8_t *)data;
  a = ctx->a;
  b = ctx->b;
  c = ctx->c;
  d = ctx->d;

  do
  {
    saved_a = a;
    saved_b = b;
    saved_c = c;
    saved_d = d;

    /* 第 1 轮 */
    STEP(F, a, b, c, d, SET(0), 0xd76aa478, 7)
    STEP(F, d, a, b, c, SET(1), 0xe8c7b756, 12)
    STEP(F, c, d, a, b, SET(2), 0x242070db, 17)
    STEP(F, b, c, d, a, SET(3), 0xc1bdceee, 22)
    STEP(F, a, b, c, d, SET(4), 0xf57c0faf, 7)
    STEP(F, d, a, b, c, SET(5), 0x4787c62a, 12)
    STEP(F, c, d, a, b, SET(6), 0xa8304613, 17)
    STEP(F, b, c, d, a, SET(7), 0xfd469501, 22)
    STEP(F, a, b, c, d, SET(8), 0x698098d8, 7)
    STEP(F, d, a, b, c, SET(9), 0x8b44f7af, 12)
    STEP(F, c, d, a, b, SET(10), 0xffff5bb1, 17)
    STEP(F, b, c, d, a, SET(11), 0x895cd7be, 22)
    STEP(F, a, b, c, d, SET(12), 0x6b901122, 7)
    STEP(F, d, a, b, c, SET(13), 0xfd987193, 12)
    STEP(F, c, d, a, b, SET(14), 0xa679438e, 17)
    STEP(F, b, c, d, a, SET(15), 0x49b40821, 22)

    /* 第 2 轮 */
    STEP(G, a, b, c, d, GET(1), 0xf61e2562, 5)
    STEP(G, d, a, b, c, GET(6), 0xc040b340, 9)
    STEP(G, c, d, a, b, GET(11), 0x265e5a51, 14)
    STEP(G, b, c, d, a, GET(0), 0xe9b6c7aa, 20)
    STEP(G, a, b, c, d, GET(5), 0xd62f105d, 5)
    STEP(G, d, a, b, c, GET(10), 0x02441453, 9)
    STEP(G, c, d, a, b, GET(15), 0xd8a1e681, 14)
    STEP(G, b, c, d, a, GET(4), 0xe7d3fbc8, 20)
    STEP(G, a, b, c, d, GET(9), 0x21e1cde6, 5)
    STEP(G, d, a, b, c, GET(14), 0xc33707d6, 9)
    STEP(G, c, d, a, b, GET(3), 0xf4d50d87, 14)
    STEP(G, b, c, d, a, GET(8), 0x455a14ed, 20)
    STEP(G, a, b, c, d, GET(13), 0xa9e3e905, 5)
    STEP(G, d, a, b, c, GET(2), 0xfcefa3f8, 9)
    STEP(G, c, d, a, b, GET(7), 0x676f02d9, 14)
    STEP(G, b, c, d, a, GET(12), 0x8d2a4c8a, 20)

    /* 第 3 轮 */
    STEP(H, a, b, c, d, GET(5), 0xfffa3942, 4)
    STEP(H, d, a, b, c, GET(8), 0x8771f681, 11)
    STEP(H, c, d, a, b, GET(11), 0x6d9d6122, 16)
    STEP(H, b, c, d, a, GET(14), 0xfde5380c, 23)
    STEP(H, a, b, c, d, GET(1), 0xa4beea44, 4)
    STEP(H, d, a, b, c, GET(4), 0x4bdecfa9, 11)
    STEP(H, c, d, a, b, GET(7), 0xf6bb4b60, 16)
    STEP(H, b, c, d, a, GET(10), 0xbebfbc70, 23)
    STEP(H, a, b, c, d, GET(13), 0x289b7ec6, 4)
    STEP(H, d, a, b, c, GET(0), 0xeaa127fa, 11)
    STEP(H, c, d, a, b, GET(3), 0xd4ef3085, 16)
    STEP(H, b, c, d, a, GET(6), 0x04881d05, 23)
    STEP(H, a, b, c, d, GET(9), 0xd9d4d039, 4)
    STEP(H, d, a, b, c, GET(12), 0xe6db99e5, 11)
    STEP(H, c, d, a, b, GET(15), 0x1fa27cf8, 16)
    STEP(H, b, c, d, a, GET(2), 0xc4ac5665, 23)

    /* 第 4 轮 */
    STEP(I, a, b, c, d, GET(0), 0xf4292244, 6)
    STEP(I, d, a, b, c, GET(7), 0x432aff97, 10)
    STEP(I, c, d, a, b, GET(14), 0xab9423a7, 15)
    STEP(I, b, c, d, a, GET(5), 0xfc93a039, 21)
    STEP(I, a, b, c, d, GET(12), 0x655b59c3, 6)
    STEP(I, d, a, b, c, GET(3), 0x8f0ccc92, 10)
    STEP(I, c, d, a, b, GET(10), 0xffeff47d, 15)
    STEP(I, b, c, d, a, GET(1), 0x85845dd1, 21)
    STEP(I, a, b, c, d, GET(8), 0x6fa87e4f, 6)
    STEP(I, d, a, b, c, GET(15), 0xfe2ce6e0, 10)
    STEP(I, c, d, a, b, GET(6), 0xa3014314, 15)
    STEP(I, b, c, d, a, GET(13), 0x4e0811a1, 21)
    STEP(I, a, b, c, d, GET(4), 0xf7537e82, 6)
    STEP(I, d, a, b, c, GET(11), 0xbd3af235, 10)
    STEP(I, c, d, a, b, GET(2), 0x2ad7d2bb, 15)
    STEP(I, b, c, d, a, GET(9), 0xeb86d391, 21)

    a += saved_a;
    b += saved_b;
    c += saved_c;
    d += saved_d;

    ptr += 64;
  } while (size -= 64);

  ctx->a = a;
  ctx->b = b;
  ctx->c = c;
  ctx->d = d;

  return ptr;
}

/// @brief 初始化 MD5 上下文状态。
/// @param ctx_buf [out] 待初始化的 MD5 上下文结构。
static void _md5_init(void *ctx_buf)
{
  struct md5_ctx *ctx = (struct md5_ctx *)ctx_buf;
  ctx->a = 0x67452301;
  ctx->b = 0xefcdab89;
  ctx->c = 0x98badcfe;
  ctx->d = 0x10325476;
  ctx->lo = 0;
  ctx->hi = 0;
}

/// @brief 用输入字节更新 MD5 上下文。
/// @param ctx_buf [in,out] MD5 上下文结构。
/// @param data [in] 待折算进摘要的输入字节。
/// @param size 输入字节数。
static void _md5_update(void *ctx_buf, const void *data, size_t size)
{
  struct md5_ctx *ctx = (struct md5_ctx *)ctx_buf;
  const uint8_t *data_ptr = (const uint8_t *)data;
  uint32_t saved_lo;
  uint32_t used, avail;

  saved_lo = ctx->lo;
  if ((ctx->lo = (saved_lo + (uint32_t)size) & 0x1fffffff) < saved_lo)
  {
    ctx->hi++;
  }
  ctx->hi += (uint32_t)(size >> 29);

  used = saved_lo & 0x3f;

  if (used)
  {
    avail = 64 - used;

    if (size < avail)
    {
      if (size)
      {
        memcpy(&ctx->buffer[used], data_ptr, size);
      }
      return;
    }

    memcpy(&ctx->buffer[used], data_ptr, avail);
    data_ptr += avail;
    size -= avail;
    _md5_body(ctx, ctx->buffer, 64);
  }

  if (size >= 64)
  {
    data_ptr = _md5_body(ctx, data_ptr, size & ~(size_t)0x3f);
    size &= 0x3f;
  }

  if (size)
  {
    memcpy(ctx->buffer, data_ptr, size);
  }
}

/// @brief 收尾 MD5 计算并写出 16 字节摘要。
/// @param result [out] 用于存放计算所得摘要的 16 字节缓冲区。
/// @param ctx_buf [in,out] MD5 上下文结构；返回时被清零。
static void _md5_final(uint8_t *result, void *ctx_buf)
{
  struct md5_ctx *ctx = (struct md5_ctx *)ctx_buf;
  uint32_t used, avail;

  used = ctx->lo & 0x3f;
  ctx->buffer[used++] = 0x80;
  avail = 64 - used;

  if (avail < 8)
  {
    memset(&ctx->buffer[used], 0, avail);
    _md5_body(ctx, ctx->buffer, 64);
    used = 0;
    avail = 64;
  }

  memset(&ctx->buffer[used], 0, avail - 8);

  ctx->lo <<= 3;
  md5_store_le32(&ctx->buffer[56], ctx->lo);
  md5_store_le32(&ctx->buffer[60], ctx->hi);
  _md5_body(ctx, ctx->buffer, 64);
  md5_store_le32(&result[0], ctx->a);
  md5_store_le32(&result[4], ctx->b);
  md5_store_le32(&result[8], ctx->c);
  md5_store_le32(&result[12], ctx->d);
  memset(ctx, 0, sizeof(*ctx));
}

error_t md5(void *md5_out, const void *data, size_t len)
{
  struct md5_ctx context;
  MD5_ASSERT(md5_out != NULL, EINVAL);
  MD5_ASSERT(data != NULL || len == 0, EINVAL);

  _md5_init(&context);
  _md5_update(&context, data, len);
  _md5_final((uint8_t *)md5_out, &context);
  return 0;
}
