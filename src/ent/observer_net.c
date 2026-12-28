// Ported to C from ZeroBerry (https://github.com/int3/zeroberry), by Jez Ng,
// under its MIT License; see belief_net.h for the notice.
#include "observer_net.h"

#include "../compat/cblas.h"
#include "../compat/cfile.h"
#include "../compat/nn_kernels.h"
#include "../util/io_util.h"
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// The BLAS of the build, when the Makefile links one (compat/cblas.h).
#if COMPAT_CBLAS
#define OBSERVER_USE_BLAS 1
#endif

enum {
  BOARD_DIM_ = 15,
  TOKENS = 1 + OBSERVER_SQUARES + OBSERVER_TILES, // game state, squares, tiles
  MAX_LAYERS = 8,
  GLOBAL_FEATS = 10,
  SQUARE_FEATS = 62,
  TILE_FEATS = 7,
  MOVE_SCALARS = 9,
  SCORE_CHUNK = 512, // moves scored together
};

typedef struct Tensor {
  char *name;
  int ndim;
  int dims[4];
  const float *data;
} Tensor;

// One transformer layer. The weights of its linear maps are transposed.
typedef struct Block {
  const float *ln1_w, *ln1_b, *qkv_w, *qkv_b, *proj_w, *proj_b;
  const float *ln2_w, *ln2_b, *fc1_w, *fc1_b, *fc2_w, *fc2_b;
} Block;

struct ObserverNet {
  float *storage;
  float *derived; // transposed weights and tables made when loading
  float *derived_next;
  Tensor *tensors;
  int num_tensors;
  int d_model, n_heads, n_layers, d_ff, d_sq, d_leave_static, d_leave_ctx,
      d_hidden, d_inter, residual_spread, use_interaction;
  const float *cls_base, *sq_pos_emb, *tile_token_emb;
  const float *bonus_types, *tile_init_counts, *tile_scores_norm;
  const float *scalar_w, *scalar_b, *sq_feat_w, *sq_feat_b;
  const float *tile_stat_w, *tile_stat_b;
  const float *board_tile_emb, *bonus_emb, *row_emb, *col_emb;
  Block block[MAX_LAYERS];
  const float *trunk_ln_w, *trunk_ln_b;
  const float *sq_q_w, *sq_q_b, *tile_ctx_w, *tile_ctx_b;
  const float *placed_tile_emb, *placed_blank_emb;
  const float *leave_w, *leave_b, *q_cls_w, *q_move_w, *q_move_b;
  const float *q_ln1_w, *q_ln1_b, *q_fc2_w, *q_fc2_b, *q_ln2_w, *q_ln2_b;
  const float *sq_inter_w, *inter_out_w;
  const float *wdl_w, *wdl_b, *spread_w, *spread_b;
  // [2][27][d_inter]: the placed tile's side of the square-and-letter
  // product, for each letter, played from a tile [0] or from a blank [1].
  const float *tile_inter;
};

// ---------------------------------------------------------------- products

// c[m x n] = a[m x k] * b[k x n] + bias[n]. Each matrix is stored by rows and
// has its own distance between rows. bias may be NULL.
static void mat_mul(const float *a, int lda, const float *b, int ldb,
                    const float *bias, float *c, int ldc, int m, int k, int n) {
#ifdef OBSERVER_USE_BLAS
  if (m == 0) {
    return;
  }
  for (int i = 0; i < m; i++) {
    float *row = c + (size_t)i * ldc;
    if (bias == NULL) {
      memset(row, 0, (size_t)n * sizeof(float));
    } else {
      memcpy(row, bias, (size_t)n * sizeof(float));
    }
  }
  compat_cblas_sgemm(false, m, n, k, 1.0F, a, lda, b, ldb, 1.0F, c, ldc);
#else
  nnk_matmul(a, lda, b, ldb, bias, c, ldc, m, k, n);
#endif
}

// y[rows x out] = x[rows x in] * w + bias, with w transposed: [in x out].
static void linear(const float *x, const float *w, const float *bias, float *y,
                   int rows, int in, int out) {
  mat_mul(x, in, w, out, bias, y, out, rows, in, out);
}

// ---------------------------------------------------------------- loading

static const Tensor *find(const ObserverNet *net, const char *name) {
  for (int i = 0; i < net->num_tensors; i++) {
    if (strcmp(net->tensors[i].name, name) == 0) {
      return &net->tensors[i];
    }
  }
  return NULL;
}

static int tensor_size(const Tensor *t) {
  int n = 1;
  for (int i = 0; i < t->ndim; i++) {
    n *= t->dims[i];
  }
  return n;
}

// Looks a tensor up and checks its size; records the first failure.
static const float *need(const ObserverNet *net, const char *name, int size,
                         const char **error) {
  const Tensor *t = find(net, name);
  if (t == NULL || tensor_size(t) != size) {
    if (*error == NULL) {
      static char message[160];
      (void)snprintf(message, sizeof(message), "tensor %s is %s", name,
                     t == NULL ? "missing" : "the wrong size");
      *error = message;
    }
    return NULL;
  }
  return t->data;
}

// Looks up the weight of a linear map, stored [out][in], and returns a copy
// laid out [in][out], so that multiplying by it runs along memory.
static const float *need_transposed(ObserverNet *net, const char *name, int out,
                                    int in, const char **error) {
  const float *w = need(net, name, out * in, error);
  if (w == NULL) {
    return NULL;
  }
  float *t = net->derived_next;
  net->derived_next += (size_t)out * in;
  for (int o = 0; o < out; o++) {
    for (int i = 0; i < in; i++) {
      t[(size_t)i * out + o] = w[(size_t)o * in + i];
    }
  }
  return t;
}

static int config_value(const ObserverNet *net, const char *key, int fallback) {
  char name[64];
  (void)snprintf(name, sizeof(name), "cfg.%s", key);
  const Tensor *t = find(net, name);
  return t == NULL ? fallback : (int)lroundf(t->data[0]);
}

static uint32_t read_u32(const unsigned char **p, const unsigned char *end,
                         int *ok) {
  if (end - *p < 4) {
    *ok = 0;
    return 0;
  }
  const unsigned char *b = *p;
  *p += 4;
  return (uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) |
         ((uint32_t)b[3] << 24);
}

void observer_net_free(ObserverNet *net) {
  if (net == NULL) {
    return;
  }
  for (int i = 0; i < net->num_tensors; i++) {
    free(net->tensors[i].name);
  }
  free(net->tensors);
  free(net->storage);
  free(net->derived);
  free(net);
}

ObserverNet *observer_net_load(const char *path, const char **error) {
  *error = NULL;
  // cfile_open: a path that is not ASCII opens on Windows too.
  FILE *f = cfile_open(path, "rb", false);
  if (f == NULL) {
    *error = "cannot open the weights file";
    return NULL;
  }
  long size = -1;
  if (fseek(f, 0, SEEK_END) == 0) {
    size = ftell(f);
  }
  unsigned char *bytes = NULL;
  if (size > 0 && fseek(f, 0, SEEK_SET) == 0) {
    bytes = malloc((size_t)size);
  }
  if (bytes == NULL || fread(bytes, 1, (size_t)size, f) != (size_t)size) {
    (void)fclose(f);
    free(bytes);
    *error = "cannot read the weights file";
    return NULL;
  }
  (void)fclose(f);
  const unsigned char *p = bytes;
  const unsigned char *end = bytes + size;
  int ok = 1;
  if (size < 12 || memcmp(p, "ZBNW", 4) != 0) {
    free(bytes);
    *error = "not a network weights file";
    return NULL;
  }
  p += 4;
  const uint32_t version = read_u32(&p, end, &ok);
  const uint32_t count = read_u32(&p, end, &ok);
  if (version != 1 || count > 100000) {
    free(bytes);
    *error = "unsupported weights file version";
    return NULL;
  }
  ObserverNet *net = calloc_or_die(1, sizeof(ObserverNet));
  net->tensors = calloc_or_die(count, sizeof(Tensor));
  // The values are copied out so that they are aligned floats.
  net->storage = malloc_or_die((size_t)size);
  float *store = net->storage;
  for (uint32_t i = 0; ok && i < count; i++) {
    Tensor *t = &net->tensors[i];
    const uint32_t name_len = read_u32(&p, end, &ok);
    if (!ok || name_len > 200 || (uint32_t)(end - p) < name_len) {
      ok = 0;
      break;
    }
    t->name = malloc_or_die(name_len + 1);
    memcpy(t->name, p, name_len);
    t->name[name_len] = '\0';
    p += name_len;
    net->num_tensors++;
    t->ndim = (int)read_u32(&p, end, &ok);
    if (!ok || t->ndim > 4) {
      ok = 0;
      break;
    }
    long n = 1;
    for (int d = 0; d < t->ndim; d++) {
      t->dims[d] = (int)read_u32(&p, end, &ok);
      n *= t->dims[d];
    }
    if (!ok || n < 0 || (end - p) / 4 < n) {
      ok = 0;
      break;
    }
    for (long j = 0; j < n; j++) {
      uint32_t bits = read_u32(&p, end, &ok);
      memcpy(&store[j], &bits, 4);
    }
    t->data = store;
    store += n;
  }
  free(bytes);
  if (!ok) {
    observer_net_free(net);
    *error = "the weights file is cut short or damaged";
    return NULL;
  }

  net->d_model = config_value(net, "d_model", 192);
  net->n_heads = config_value(net, "n_heads", 6);
  net->n_layers = config_value(net, "n_layers", 4);
  net->d_ff = config_value(net, "d_ff", 576);
  net->d_sq = config_value(net, "d_sq_proj", 64);
  net->d_leave_static = config_value(net, "d_leave_static", 128);
  net->d_leave_ctx = config_value(net, "d_leave_ctx", 32);
  net->d_hidden = config_value(net, "d_q_hidden", 256);
  net->d_inter = config_value(net, "d_sq_interact", 32);
  net->residual_spread = config_value(net, "residual_spread", 0);
  net->use_interaction = config_value(net, "use_sq_tile_interaction", 0);
  if (config_value(net, "use_move_perimeter", 0) != 0) {
    observer_net_free(net);
    *error = "networks with move perimeter features are not supported";
    return NULL;
  }
  const int d = net->d_model;
  const int dq = net->d_sq;
  const int dh = net->d_hidden;
  // Room for a transposed copy of every weight (the file is larger than its
  // values) and for the table of placed-tile products.
  net->derived = malloc_or_die(
      (size_t)size + sizeof(float) * 2 * OBSERVER_TILES *
                         (size_t)(net->d_inter > 0 ? net->d_inter : 0));
  net->derived_next = net->derived;
  if (net->n_layers > MAX_LAYERS || net->n_heads < 1 || d % net->n_heads != 0) {
    observer_net_free(net);
    *error = "the network is larger than this build supports";
    return NULL;
  }
  net->cls_base = need(net, "cls_base", d, error);
  net->sq_pos_emb = need(net, "sq_pos_emb", OBSERVER_SQUARES * d, error);
  net->tile_token_emb = need(net, "tile_token_emb", OBSERVER_TILES * d, error);
  net->bonus_types = need(net, "bonus_types", OBSERVER_SQUARES, error);
  net->tile_init_counts = need(net, "tile_init_counts", OBSERVER_TILES, error);
  net->tile_scores_norm = need(net, "tile_scores_norm", OBSERVER_TILES, error);
  net->scalar_w =
      need_transposed(net, "scalar_proj.weight", d, GLOBAL_FEATS, error);
  net->scalar_b = need(net, "scalar_proj.bias", d, error);
  net->sq_feat_w =
      need_transposed(net, "sq_feat_proj.weight", d, SQUARE_FEATS, error);
  net->sq_feat_b = need(net, "sq_feat_proj.bias", d, error);
  net->tile_stat_w =
      need_transposed(net, "tile_stat_proj.weight", d, TILE_FEATS, error);
  net->tile_stat_b = need(net, "tile_stat_proj.bias", d, error);
  net->board_tile_emb =
      need(net, "board_tile_emb.weight", OBSERVER_TILES * d, error);
  net->bonus_emb = need(net, "bonus_emb.weight", 5 * d, error);
  net->row_emb = need(net, "row_emb.weight", BOARD_DIM_ * d, error);
  net->col_emb = need(net, "col_emb.weight", BOARD_DIM_ * d, error);
  char name[128];
  for (int i = 0; i < net->n_layers; i++) {
    Block *blk = &net->block[i];
#define GET(field, suffix, size)                                               \
  (void)snprintf(name, sizeof(name), "blocks.%d.%s", i, suffix);               \
  blk->field = need(net, name, size, error)
#define GET_T(field, suffix, out, in)                                          \
  (void)snprintf(name, sizeof(name), "blocks.%d.%s", i, suffix);               \
  blk->field = need_transposed(net, name, out, in, error)
    GET(ln1_w, "ln1.weight", d);
    GET(ln1_b, "ln1.bias", d);
    GET_T(qkv_w, "qkv.weight", 3 * d, d);
    GET(qkv_b, "qkv.bias", 3 * d);
    GET_T(proj_w, "proj.weight", d, d);
    GET(proj_b, "proj.bias", d);
    GET(ln2_w, "ln2.weight", d);
    GET(ln2_b, "ln2.bias", d);
    GET_T(fc1_w, "fc1.weight", net->d_ff, d);
    GET(fc1_b, "fc1.bias", net->d_ff);
    GET_T(fc2_w, "fc2.weight", d, net->d_ff);
    GET(fc2_b, "fc2.bias", d);
#undef GET
#undef GET_T
  }
  net->trunk_ln_w = need(net, "trunk_ln.weight", d, error);
  net->trunk_ln_b = need(net, "trunk_ln.bias", d, error);
  net->sq_q_w = need_transposed(net, "sq_q_proj.weight", dq, d, error);
  net->sq_q_b = need(net, "sq_q_proj.bias", dq, error);
  net->tile_ctx_w =
      need_transposed(net, "tile_ctx_proj.weight", net->d_leave_ctx, d, error);
  net->tile_ctx_b = need(net, "tile_ctx_proj.bias", net->d_leave_ctx, error);
  net->placed_tile_emb =
      need(net, "placed_tile_emb.weight", OBSERVER_TILES * dq, error);
  net->placed_blank_emb = need(net, "placed_blank_emb.weight", 2 * dq, error);
  net->leave_w = need_transposed(net, "leave_static_proj.weight",
                                 net->d_leave_static, OBSERVER_TILES, error);
  net->leave_b =
      need(net, "leave_static_proj.bias", net->d_leave_static, error);
  const int move_in =
      2 * dq + net->d_leave_static + net->d_leave_ctx + MOVE_SCALARS;
  net->q_cls_w = need_transposed(net, "q_cls_fc1.weight", dh, d, error);
  net->q_move_w = need_transposed(net, "q_move_fc1.weight", dh, move_in, error);
  net->q_move_b = need(net, "q_move_fc1.bias", dh, error);
  net->q_ln1_w = need(net, "q_ln1.weight", dh, error);
  net->q_ln1_b = need(net, "q_ln1.bias", dh, error);
  net->q_fc2_w = need_transposed(net, "q_fc2.weight", dh, dh, error);
  net->q_fc2_b = need(net, "q_fc2.bias", dh, error);
  net->q_ln2_w = need(net, "q_ln2.weight", dh, error);
  net->q_ln2_b = need(net, "q_ln2.bias", dh, error);
  net->wdl_w = need_transposed(net, "wdl_head.weight", 3, dh, error);
  net->wdl_b = need(net, "wdl_head.bias", 3, error);
  net->spread_w = need_transposed(net, "spread_head.weight", 1, dh, error);
  net->spread_b = need(net, "spread_head.bias", 1, error);
  const float *tile_inter_w = NULL;
  if (net->use_interaction) {
    const int di = net->d_inter;
    net->sq_inter_w =
        need_transposed(net, "sq_inter_proj.weight", di, dq, error);
    tile_inter_w =
        need_transposed(net, "tile_inter_proj.weight", di, dq, error);
    net->inter_out_w =
        need_transposed(net, "sq_inter_out.weight", dq, di, error);
  }
  if (*error != NULL) {
    observer_net_free(net);
    return NULL;
  }
  if (net->use_interaction) {
    // The placed tile's side of the product depends only on the letter and
    // on whether a blank plays it, so it is worked out once here.
    const int di = net->d_inter;
    float *sums =
        malloc_or_die(sizeof(float) * 2 * OBSERVER_TILES * (size_t)dq);
    for (int blank = 0; blank < 2; blank++) {
      for (int t = 0; t < OBSERVER_TILES; t++) {
        float *row = sums + (size_t)(blank * OBSERVER_TILES + t) * dq;
        for (int e = 0; e < dq; e++) {
          row[e] = net->placed_tile_emb[(size_t)t * dq + e] +
                   net->placed_blank_emb[(size_t)blank * dq + e];
        }
      }
    }
    float *table = net->derived_next;
    net->derived_next += (size_t)2 * OBSERVER_TILES * di;
    mat_mul(sums, dq, tile_inter_w, di, NULL, table, di, 2 * OBSERVER_TILES, dq,
            di);
    net->tile_inter = table;
    free(sums);
  }
  return net;
}

// ---------------------------------------------------------------- layers

// Turns each row of the n x n attention scores into weights that sum to 1.
static void softmax_rows(float *scores, int n) {
#ifdef OBSERVER_USE_BLAS
  for (int i = 0; i < n; i++) {
    float *row = scores + (size_t)i * n;
    float top = 0.0F;
    vDSP_maxv(row, 1, &top, (vDSP_Length)n);
    const float shift = -top;
    vDSP_vsadd(row, 1, &shift, row, 1, (vDSP_Length)n);
    vvexpf(row, row, &n);
    float total = 0.0F;
    vDSP_sve(row, 1, &total, (vDSP_Length)n);
    vDSP_vsdiv(row, 1, &total, row, 1, (vDSP_Length)n);
  }
#else
  nnk_softmax_rows(scores, n, n, n);
#endif
}

// Buffers for encoding one position.
typedef struct TrunkWork {
  float *x;      // [TOKENS][d_model]
  float *normed; // [TOKENS][d_model]
  float *qkv;    // [TOKENS][3 * d_model]
  float *query;  // [TOKENS][head width]
  float *keys;   // [head width][TOKENS]
  float *attn;   // [TOKENS][TOKENS]
  float *mixed;  // [TOKENS][d_model]
  float *hidden; // [TOKENS][d_ff]
  float *feats;  // [OBSERVER_SQUARES][SQUARE_FEATS]
} TrunkWork;

// One pre-norm transformer layer over the tokens of one position, in place.
static void trunk_block(const ObserverNet *net, const Block *blk,
                        TrunkWork *w) {
  const int n = TOKENS;
  const int d = net->d_model;
  const int heads = net->n_heads;
  const int dh = d / heads;
  // Queries and keys are each scaled by the fourth root of 1 / width, as
  // PyTorch does, so that their product is scaled by 1 / sqrt(width).
  const float scale = sqrtf(1.0F / sqrtf((float)dh));
  nnk_layer_norm(w->x, blk->ln1_w, blk->ln1_b, w->normed, n, d);
  linear(w->normed, blk->qkv_w, blk->qkv_b, w->qkv, n, d, 3 * d);
  // A row of qkv holds the queries of every head, then the keys, then the
  // values.
  for (int h = 0; h < heads; h++) {
    for (int i = 0; i < n; i++) {
      const float *q = w->qkv + (size_t)i * 3 * d + (size_t)h * dh;
      const float *k = q + d;
      for (int e = 0; e < dh; e++) {
        w->query[(size_t)i * dh + e] = q[e] * scale;
        w->keys[(size_t)e * n + i] = k[e] * scale;
      }
    }
    mat_mul(w->query, dh, w->keys, n, NULL, w->attn, n, n, dh, n);
    softmax_rows(w->attn, n);
    mat_mul(w->attn, n, w->qkv + (size_t)2 * d + (size_t)h * dh, 3 * d, NULL,
            w->mixed + (size_t)h * dh, d, n, n, dh);
  }
  linear(w->mixed, blk->proj_w, blk->proj_b, w->normed, n, d, d);
  for (int i = 0; i < n * d; i++) {
    w->x[i] += w->normed[i];
  }
  nnk_layer_norm(w->x, blk->ln2_w, blk->ln2_b, w->normed, n, d);
  linear(w->normed, blk->fc1_w, blk->fc1_b, w->hidden, n, d, net->d_ff);
  nnk_gelu(w->hidden, w->hidden, (size_t)n * (size_t)net->d_ff);
  linear(w->hidden, blk->fc2_w, blk->fc2_b, w->normed, n, net->d_ff, d);
  for (int i = 0; i < n * d; i++) {
    w->x[i] += w->normed[i];
  }
}

// What the move scorer needs from each position.
typedef struct Encoded {
  float *cls_h;    // [positions][d_hidden]
  float *sq_q;     // [positions][225][d_sq]
  float *sq_inter; // [positions][225][d_inter]
  float *tile_ctx; // [positions][27][d_leave_ctx]
  float *lead;     // [positions] mover's score minus opponent's
} Encoded;

// Runs the trunk on position b and stores its projections.
static void encode_position(const ObserverNet *net,
                            const ObserverPositions *pos, int b, TrunkWork *w,
                            Encoded *enc) {
  const int d = net->d_model;
  const uint8_t *board = pos->board_tiles + (size_t)b * OBSERVER_SQUARES;
  const uint8_t *is_blank = pos->board_is_blank + (size_t)b * OBSERVER_SQUARES;
  const int32_t *cross_sets =
      pos->cross_sets + (size_t)b * OBSERVER_SQUARES * 2;
  const int32_t *cross_scores =
      pos->cross_scores + (size_t)b * OBSERVER_SQUARES * 2;
  const uint8_t *anchors = pos->anchors + (size_t)b * OBSERVER_SQUARES * 2;
  const uint8_t *rack = pos->my_rack + (size_t)b * OBSERVER_TILES;
  const uint8_t *unseen = pos->unseen_counts + (size_t)b * OBSERVER_TILES;
  const int32_t *scalars = pos->scalars + (size_t)b * OBSERVER_SCALARS;

  // Token 0: the state of the game.
  const float my_score = (float)scalars[0];
  const float opp_score = (float)scalars[1];
  const float bag = (float)scalars[2];
  int rack_total = 0;
  for (int t = 0; t < OBSERVER_TILES; t++) {
    rack_total += rack[t];
  }
  float global[GLOBAL_FEATS];
  global[0] = my_score / 400.0F;
  global[1] = opp_score / 400.0F;
  global[2] = (my_score - opp_score) / 100.0F;
  global[3] = bag / 86.0F;
  global[4] = scalars[2] == 0 ? 1.0F : 0.0F;
  global[5] = scalars[2] >= 7 ? 1.0F : 0.0F;
  global[6] = (float)scalars[3] / 7.0F;
  global[7] = (float)rack_total / 7.0F;
  global[8] = (float)scalars[4] / 6.0F;
  global[9] = (float)scalars[5] / 30.0F;
  linear(global, net->scalar_w, net->scalar_b, w->x, 1, GLOBAL_FEATS, d);
  for (int e = 0; e < d; e++) {
    w->x[e] += net->cls_base[e];
  }

  // Tokens 1 to 225: the squares. Features: blank, occupied, anchors (2),
  // cross scores (2), the bits of both cross-sets (27 each), and the share of
  // the 26 letters each cross-set allows (2).
  for (int sq = 0; sq < OBSERVER_SQUARES; sq++) {
    float *f = w->feats + (size_t)sq * SQUARE_FEATS;
    f[0] = (float)is_blank[sq];
    f[1] = board[sq] > 0 ? 1.0F : 0.0F;
    for (int dir = 0; dir < 2; dir++) {
      const uint32_t bits = (uint32_t)cross_sets[sq * 2 + dir];
      int letters = 0;
      for (int t = 0; t < OBSERVER_TILES; t++) {
        const int bit = (int)((bits >> t) & 1U);
        f[6 + dir * OBSERVER_TILES + t] = (float)bit;
        if (t > 0) {
          letters += bit;
        }
      }
      f[2 + dir] = (float)anchors[sq * 2 + dir];
      f[4 + dir] = (float)cross_scores[sq * 2 + dir] / 30.0F;
      f[60 + dir] = (float)letters / 26.0F;
    }
  }
  float *squares = w->x + d;
  linear(w->feats, net->sq_feat_w, net->sq_feat_b, w->normed, OBSERVER_SQUARES,
         SQUARE_FEATS, d);
  for (int sq = 0; sq < OBSERVER_SQUARES; sq++) {
    const float *tile = net->board_tile_emb + (size_t)board[sq] * d;
    const float *bonus =
        net->bonus_emb + (size_t)lroundf(net->bonus_types[sq]) * d;
    const float *row = net->row_emb + (size_t)(sq / BOARD_DIM_) * d;
    const float *col = net->col_emb + (size_t)(sq % BOARD_DIM_) * d;
    const float *place = net->sq_pos_emb + (size_t)sq * d;
    const float *proj = w->normed + (size_t)sq * d;
    float *token = squares + (size_t)sq * d;
    for (int e = 0; e < d; e++) {
      token[e] = tile[e] + bonus[e] + row[e] + col[e] + place[e] + proj[e];
    }
  }

  // Tokens 226 to 252: the tile types. Features: count on the rack / 7,
  // on the rack, on the rack twice, unseen share of the full set, unseen
  // / 12, points / 10, full set / 12.
  float stats[OBSERVER_TILES * TILE_FEATS];
  for (int t = 0; t < OBSERVER_TILES; t++) {
    const float full = net->tile_init_counts[t];
    float *s = stats + (size_t)t * TILE_FEATS;
    s[0] = (float)rack[t] / 7.0F;
    s[1] = rack[t] > 0 ? 1.0F : 0.0F;
    s[2] = rack[t] >= 2 ? 1.0F : 0.0F;
    s[3] = (float)unseen[t] / (full < 1.0F ? 1.0F : full);
    s[4] = (float)unseen[t] / 12.0F;
    s[5] = net->tile_scores_norm[t];
    s[6] = full / 12.0F;
  }
  float *tiles = squares + (size_t)OBSERVER_SQUARES * d;
  linear(stats, net->tile_stat_w, net->tile_stat_b, tiles, OBSERVER_TILES,
         TILE_FEATS, d);
  for (int i = 0; i < OBSERVER_TILES * d; i++) {
    tiles[i] += net->tile_token_emb[i];
  }

  for (int l = 0; l < net->n_layers; l++) {
    trunk_block(net, &net->block[l], w);
  }
  nnk_layer_norm(w->x, net->trunk_ln_w, net->trunk_ln_b, w->x, TOKENS, d);

  // Projections for the move scorer.
  const int dq = net->d_sq;
  float *sq_q = enc->sq_q + (size_t)b * OBSERVER_SQUARES * dq;
  linear(w->x, net->q_cls_w, NULL, enc->cls_h + (size_t)b * net->d_hidden, 1, d,
         net->d_hidden);
  linear(squares, net->sq_q_w, net->sq_q_b, sq_q, OBSERVER_SQUARES, d, dq);
  linear(tiles, net->tile_ctx_w, net->tile_ctx_b,
         enc->tile_ctx + (size_t)b * OBSERVER_TILES * net->d_leave_ctx,
         OBSERVER_TILES, d, net->d_leave_ctx);
  if (net->use_interaction) {
    linear(sq_q, net->sq_inter_w, NULL,
           enc->sq_inter + (size_t)b * OBSERVER_SQUARES * net->d_inter,
           OBSERVER_SQUARES, dq, net->d_inter);
  }
  enc->lead[b] = (float)(scalars[0] - scalars[1]);
}

// Buffers for scoring one chunk of moves.
typedef struct ScoreWork {
  float *feat;    // [SCORE_CHUNK][move features]
  float *product; // [SCORE_CHUNK * 15][d_inter], one row per placed tile
  float *bound;   // [SCORE_CHUNK * 15][d_sq]
  float *leave;   // [SCORE_CHUNK][27]
  float *h1;      // [SCORE_CHUNK][d_hidden]
  float *h2;      // [SCORE_CHUNK][d_hidden]
  float *heads;   // [SCORE_CHUNK][4]: loss, draw, win, spread
} ScoreWork;

// The square under tile k of a placement.
static int move_square(const ObserverMoves *mv, int i, int k) {
  int row = mv->row[i] + (mv->dir[i] == 1 ? k : 0);
  int col = mv->col[i] + (mv->dir[i] == 1 ? 0 : k);
  if (row > BOARD_DIM_ - 1) {
    row = BOARD_DIM_ - 1;
  }
  if (col > BOARD_DIM_ - 1) {
    col = BOARD_DIM_ - 1;
  }
  return row * BOARD_DIM_ + col;
}

// Scores moves [first, first + count), count <= SCORE_CHUNK.
static void score_chunk(const ObserverNet *net, const Encoded *enc,
                        const ObserverMoves *mv, int first, int count,
                        ScoreWork *w, float *q_wp, float *q_sp) {
  const int dq = net->d_sq;
  const int di = net->d_inter;
  const int dls = net->d_leave_static;
  const int dlc = net->d_leave_ctx;
  const int dh = net->d_hidden;
  const int width = 2 * dq + dls + dlc + MOVE_SCALARS;

  // The square-and-letter products of every tile placed in the chunk go
  // through their output map together.
  if (net->use_interaction) {
    int rows = 0;
    for (int m = 0; m < count; m++) {
      const int i = first + m;
      if (mv->move_type[i] != OBSERVER_MOVE_PLACEMENT) {
        continue;
      }
      const uint8_t *tiles = mv->tiles + (size_t)i * OBSERVER_MOVE_TILES;
      const uint8_t *blanks =
          mv->tile_is_blank + (size_t)i * OBSERVER_MOVE_TILES;
      const float *sq_inter =
          enc->sq_inter + (size_t)mv->position[i] * OBSERVER_SQUARES * di;
      for (int k = 0; k < OBSERVER_MOVE_TILES; k++) {
        if (tiles[k] == 0) {
          continue;
        }
        const float *square = sq_inter + (size_t)move_square(mv, i, k) * di;
        const float *tile =
            net->tile_inter +
            (size_t)((blanks[k] != 0 ? OBSERVER_TILES : 0) + tiles[k]) * di;
        float *row = w->product + (size_t)rows * di;
        for (int e = 0; e < di; e++) {
          row[e] = square[e] * tile[e];
        }
        rows++;
      }
    }
    mat_mul(w->product, di, net->inter_out_w, dq, NULL, w->bound, dq, rows, di,
            dq);
  }

  int rows = 0;
  for (int m = 0; m < count; m++) {
    const int i = first + m;
    const int position = mv->position[i];
    const int type = mv->move_type[i];
    const int is_place = type == OBSERVER_MOVE_PLACEMENT;
    const int is_exchange = type == OBSERVER_MOVE_EXCHANGE;
    const uint8_t *tiles = mv->tiles + (size_t)i * OBSERVER_MOVE_TILES;
    const uint8_t *blanks = mv->tile_is_blank + (size_t)i * OBSERVER_MOVE_TILES;
    const float *sq_q = enc->sq_q + (size_t)position * OBSERVER_SQUARES * dq;
    float *feat = w->feat + (size_t)m * width;

    // The placed tiles: each is its square's projection plus the letter's and
    // the blank's embeddings (plus the product); the move takes their mean
    // and their largest value. Squares played through hold no placed tile.
    float *mean = feat;
    float *top = feat + dq;
    int placed = 0;
    int blanks_used = 0;
    memset(mean, 0, (size_t)dq * sizeof(float));
    for (int k = 0; k < OBSERVER_MOVE_TILES; k++) {
      const int valid = is_place && tiles[k] > 0;
      if (blanks[k] > 0 &&
          (valid || (is_exchange && k < mv->tiles_length[i]))) {
        blanks_used++;
      }
      if (!valid) {
        continue;
      }
      const float *square = sq_q + (size_t)move_square(mv, i, k) * dq;
      const float *letter = net->placed_tile_emb + (size_t)tiles[k] * dq;
      const float *blank =
          net->placed_blank_emb + (size_t)(blanks[k] != 0 ? 1 : 0) * dq;
      const float *bound = w->bound + (size_t)rows * dq;
      for (int e = 0; e < dq; e++) {
        float v = square[e] + letter[e] + blank[e];
        if (net->use_interaction) {
          v += bound[e];
        }
        mean[e] += v;
        if (placed == 0 || v > top[e]) {
          top[e] = v;
        }
      }
      placed++;
      rows++;
    }
    for (int e = 0; e < dq; e++) {
      if (placed == 0) {
        top[e] = 0.0F;
      } else {
        mean[e] /= (float)placed;
        // PyTorch takes the largest over all 15 slots with the unused ones
        // set to -1e4, so that value is a floor whenever a slot is unused.
        if (placed < OBSERVER_MOVE_TILES && top[e] < -1e4F) {
          top[e] = -1e4F;
        }
      }
    }

    // The leave: counts / 7, and their mix of the tile tokens' projections.
    const uint8_t *leave_counts = mv->leave_counts + (size_t)i * OBSERVER_TILES;
    const float *tile_ctx =
        enc->tile_ctx + (size_t)position * OBSERVER_TILES * dlc;
    float *leave = w->leave + (size_t)m * OBSERVER_TILES;
    float *ctx = feat + (size_t)2 * dq + dls;
    memset(ctx, 0, (size_t)dlc * sizeof(float));
    for (int t = 0; t < OBSERVER_TILES; t++) {
      leave[t] = (float)leave_counts[t] / 7.0F;
      if (leave_counts[t] == 0) {
        continue;
      }
      for (int e = 0; e < dlc; e++) {
        ctx[e] += leave[t] * tile_ctx[(size_t)t * dlc + e];
      }
    }

    float *scalars = ctx + dlc;
    scalars[0] = (float)mv->score[i] / 50.0F;
    scalars[1] = (float)mv->tiles_played[i] / 7.0F;
    scalars[2] = (float)mv->tiles_length[i] / 15.0F;
    scalars[3] = is_place ? 1.0F : 0.0F;
    scalars[4] = is_exchange ? 1.0F : 0.0F;
    scalars[5] = type == OBSERVER_MOVE_PASS ? 1.0F : 0.0F;
    scalars[6] = (float)mv->is_bingo[i];
    scalars[7] = (float)blanks_used / 2.0F;
    scalars[8] = (is_place && mv->dir[i] == 1) ? 1.0F : 0.0F;
  }
  // The fixed projection of the leave goes straight into its columns.
  mat_mul(w->leave, OBSERVER_TILES, net->leave_w, dls, net->leave_b,
          w->feat + (size_t)2 * dq, width, count, OBSERVER_TILES, dls);

  // Two hidden layers, then the heads.
  linear(w->feat, net->q_move_w, net->q_move_b, w->h1, count, width, dh);
  for (int m = 0; m < count; m++) {
    const float *cls_h = enc->cls_h + (size_t)mv->position[first + m] * dh;
    float *h = w->h1 + (size_t)m * dh;
    for (int e = 0; e < dh; e++) {
      h[e] += cls_h[e];
    }
  }
  nnk_layer_norm(w->h1, net->q_ln1_w, net->q_ln1_b, w->h1, count, dh);
  nnk_gelu(w->h1, w->h1, (size_t)count * (size_t)dh);
  linear(w->h1, net->q_fc2_w, net->q_fc2_b, w->h2, count, dh, dh);
  nnk_layer_norm(w->h2, net->q_ln2_w, net->q_ln2_b, w->h2, count, dh);
  nnk_gelu(w->h2, w->h2, (size_t)count * (size_t)dh);
  mat_mul(w->h2, dh, net->wdl_w, 3, net->wdl_b, w->heads, 4, count, dh, 3);
  mat_mul(w->h2, dh, net->spread_w, 1, net->spread_b, w->heads + 3, 4, count,
          dh, 1);
  for (int m = 0; m < count; m++) {
    const int i = first + m;
    const float *out = w->heads + (size_t)m * 4;
    // Win probability: softmax over loss, draw, win; a draw counts half.
    float top = out[0];
    for (int c = 1; c < 3; c++) {
      if (out[c] > top) {
        top = out[c];
      }
    }
    float p[3];
    float total = 0.0F;
    for (int c = 0; c < 3; c++) {
      p[c] = expf(out[c] - top);
      total += p[c];
    }
    q_wp[i] = p[2] / total + 0.5F * (p[1] / total);
    // Spread, in hundreds of points; the network predicts the change from
    // the lead the move itself gives.
    float spread = out[3];
    if (net->residual_spread) {
      spread += (enc->lead[mv->position[i]] + (float)mv->score[i]) / 100.0F;
    }
    q_sp[i] = spread * 100.0F;
  }
}

int observer_net_score(const ObserverNet *net, const ObserverPositions *pos,
                       const ObserverMoves *moves, float *q_wp, float *q_sp) {
  for (int i = 0; i < moves->count; i++) {
    if (moves->position[i] < 0 || moves->position[i] >= pos->count) {
      return 0;
    }
  }
  if (pos->count == 0) {
    return 1;
  }
  const size_t d = (size_t)net->d_model;
  const size_t n = TOKENS;
  const size_t dh = d / (size_t)net->n_heads;
  const size_t dq = (size_t)net->d_sq;
  const size_t di = (size_t)net->d_inter;
  const size_t dls = (size_t)net->d_leave_static;
  const size_t dlc = (size_t)net->d_leave_ctx;
  const size_t hid = (size_t)net->d_hidden;
  const size_t width = 2 * dq + dls + dlc + MOVE_SCALARS;
  const size_t count = (size_t)pos->count;

  const size_t trunk_floats = n * d * 3 + n * 3 * d + n * dh * 2 + n * n +
                              n * (size_t)net->d_ff +
                              (size_t)OBSERVER_SQUARES * SQUARE_FEATS;
  const size_t enc_floats =
      count * (hid + OBSERVER_SQUARES * (dq + di) + OBSERVER_TILES * dlc + 1);
  const size_t chunk = SCORE_CHUNK;
  const size_t score_floats = chunk * (width + OBSERVER_MOVE_TILES * (di + dq) +
                                       OBSERVER_TILES + 2 * hid + 4);
  float *memory =
      malloc(sizeof(float) * (trunk_floats + enc_floats + score_floats));
  if (memory == NULL) {
    return 0;
  }
  float *next = memory;
#define TAKE(target, size)                                                     \
  target = next;                                                               \
  next += (size)
  TrunkWork trunk;
  TAKE(trunk.x, n * d);
  TAKE(trunk.normed, n * d);
  TAKE(trunk.qkv, n * 3 * d);
  TAKE(trunk.query, n * dh);
  TAKE(trunk.keys, n * dh);
  TAKE(trunk.attn, n * n);
  TAKE(trunk.mixed, n * d);
  TAKE(trunk.hidden, n * (size_t)net->d_ff);
  TAKE(trunk.feats, (size_t)OBSERVER_SQUARES * SQUARE_FEATS);
  Encoded enc;
  TAKE(enc.cls_h, count * hid);
  TAKE(enc.sq_q, count * OBSERVER_SQUARES * dq);
  TAKE(enc.sq_inter, count * OBSERVER_SQUARES * di);
  TAKE(enc.tile_ctx, count * OBSERVER_TILES * dlc);
  TAKE(enc.lead, count);
  ScoreWork score;
  TAKE(score.feat, chunk * width);
  TAKE(score.product, chunk * OBSERVER_MOVE_TILES * di);
  TAKE(score.bound, chunk * OBSERVER_MOVE_TILES * dq);
  TAKE(score.leave, chunk * OBSERVER_TILES);
  TAKE(score.h1, chunk * hid);
  TAKE(score.h2, chunk * hid);
  TAKE(score.heads, chunk * 4);
#undef TAKE

  for (int b = 0; b < pos->count; b++) {
    encode_position(net, pos, b, &trunk, &enc);
  }
  for (int first = 0; first < moves->count; first += SCORE_CHUNK) {
    const int left = moves->count - first;
    score_chunk(net, &enc, moves, first,
                left < SCORE_CHUNK ? left : SCORE_CHUNK, &score, q_wp, q_sp);
  }
  free(memory);
  return 1;
}

// ---------------------------------------------------------------- features

int observer_find_placement(const ObserverMoves *moves, int first, int last,
                            int row, int col, int dir, int tiles_length,
                            const uint8_t *tiles,
                            const uint8_t *tile_is_blank) {
  if (tiles_length < 0 || tiles_length > OBSERVER_MOVE_TILES) {
    return -1;
  }
  for (int i = first; i < last; i++) {
    if (moves->move_type[i] != OBSERVER_MOVE_PLACEMENT ||
        moves->row[i] != row || moves->col[i] != col || moves->dir[i] != dir ||
        moves->tiles_length[i] != tiles_length) {
      continue;
    }
    if (memcmp(moves->tiles + (size_t)i * OBSERVER_MOVE_TILES, tiles,
               (size_t)tiles_length) == 0 &&
        memcmp(moves->tile_is_blank + (size_t)i * OBSERVER_MOVE_TILES,
               tile_is_blank, (size_t)tiles_length) == 0) {
      return i - first;
    }
  }
  return -1;
}

static double limit(double value, double low, double high) {
  if (value < low) {
    return low;
  }
  return value > high ? high : value;
}

void observer_regret_features(const float *q_wp, const float *q_sp, int count,
                              int played, float *wp_regret, float *sp_regret) {
  *wp_regret = 0.0F;
  *sp_regret = 0.0F;
  if (played < 0 || played >= count) {
    return;
  }
  float best_wp = q_wp[0];
  float best_sp = q_sp[0];
  for (int i = 1; i < count; i++) {
    if (q_wp[i] > best_wp) {
      best_wp = q_wp[i];
    }
    if (q_sp[i] > best_sp) {
      best_sp = q_sp[i];
    }
  }
  // The differences are taken in double precision, as the Python does.
  *wp_regret = (float)limit((double)best_wp - (double)q_wp[played], 0.0, 1.0);
  *sp_regret =
      (float)limit(((double)best_sp - (double)q_sp[played]) / 50.0, 0.0, 3.0);
}
