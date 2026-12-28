// Ported to C from ZeroBerry (https://github.com/int3/zeroberry), by Jez Ng,
// under its MIT License; see belief_net.h for the notice.
#include "belief_net.h"

#include "../compat/cblas.h"
#include "../compat/cfile.h"
#include "../compat/nn_kernels.h"
#include "../util/io_util.h"
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { BOARD_DIM_ = 15, MAX_LAYERS = 8, MAX_BLOCKS = 16, MAX_TOKENS = 32 };

typedef struct Tensor {
  char *name;
  int ndim;
  int dims[4];
  const float *data;
} Tensor;

typedef struct Attn {
  const float *in_w, *in_b, *out_w, *out_b;
  const float *l1_w, *l1_b, *l2_w, *l2_b;
  const float *n1_w, *n1_b, *n2_w, *n2_b;
  int d_ff;
} Attn;

struct BeliefNet {
  float *storage;
  float
      *prepared; // the convolutions' weights as nnk_winograd_conv3x3 wants them
  Tensor *tensors;
  int num_tensors;
  int d_board, n_blocks, d_tile, n_tile_layers, n_heads, n_mix, cf_dim,
      hist_len, use_unif;
  const float *tile_board_emb, *bonus_emb, *bonus_types;
  const float *stem_w, *stem_gn_w, *stem_gn_b;
  struct {
    const float *c1, *g1w, *g1b, *c2, *g2w, *g2b;
  } block[MAX_BLOCKS];
  const float *hp0_w, *hp0_b, *hp2_w, *hp2_b, *hist_pos;
  Attn hist_layer[2];
  const float *gp0_w, *gp0_b, *gp_ln_w, *gp_ln_b, *gp3_w, *gp3_b;
  const float *tile_id_emb, *ts_w, *ts_b, *ts_ln_w, *ts_ln_b;
  Attn tile_layer[MAX_LAYERS];
  const float *tn_w, *tn_b;
  const float *pi_w, *pi_b, *keep_w, *keep_b, *exch_w, *exch_b;
};

// ---------------------------------------------------------------- loading

static const Tensor *find(const BeliefNet *net, const char *name) {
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
static const float *need(const BeliefNet *net, const char *name, int size,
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

static int config_value(const BeliefNet *net, const char *key, int fallback) {
  char name[64];
  (void)snprintf(name, sizeof(name), "cfg.%s", key);
  const Tensor *t = find(net, name);
  if (t == NULL || t->data == NULL) {
    return fallback;
  }
  const float value = t->data[0];
  return (int)lroundf(value);
}

static void load_attn(const BeliefNet *net, const char *prefix, int layer,
                      int d, int d_ff, Attn *a, const char **error) {
  char name[128];
#define GET(field, suffix, size)                                               \
  (void)snprintf(name, sizeof(name), "%s.layers.%d.%s", prefix, layer,         \
                 suffix);                                                      \
  a->field = need(net, name, size, error)
  GET(in_w, "self_attn.in_proj_weight", 3 * d * d);
  GET(in_b, "self_attn.in_proj_bias", 3 * d);
  GET(out_w, "self_attn.out_proj.weight", d * d);
  GET(out_b, "self_attn.out_proj.bias", d);
  GET(l1_w, "linear1.weight", d_ff * d);
  GET(l1_b, "linear1.bias", d_ff);
  GET(l2_w, "linear2.weight", d * d_ff);
  GET(l2_b, "linear2.bias", d);
  GET(n1_w, "norm1.weight", d);
  GET(n1_b, "norm1.bias", d);
  GET(n2_w, "norm2.weight", d);
  GET(n2_b, "norm2.bias", d);
#undef GET
  a->d_ff = d_ff;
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

void belief_net_free(BeliefNet *net) {
  if (net == NULL) {
    return;
  }
  for (int i = 0; i < net->num_tensors; i++) {
    free(net->tensors[i].name);
  }
  free(net->tensors);
  free(net->storage);
  free(net->prepared);
  free(net);
}

#if !COMPAT_CBLAS
// Transforms the weights of one convolution for nnk_winograd_conv3x3 into
// the space at *next, and returns them.
static const float *prepare_conv(const float *w, float **next, int ch_in,
                                 int ch_out) {
  float *prepared = *next;
  *next += nnk_winograd_weights(ch_in, ch_out);
  nnk_winograd_prepare(w, prepared, ch_in, ch_out);
  return prepared;
}
#endif

BeliefNet *belief_net_load(const char *path, const char **error) {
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
    *error = "not a belief network weights file";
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
  BeliefNet *net = calloc_or_die(1, sizeof(BeliefNet));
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
    belief_net_free(net);
    *error = "the weights file is cut short or damaged";
    return NULL;
  }

  net->d_board = config_value(net, "d_board", 128);
  net->n_blocks = config_value(net, "n_board_blocks", 6);
  net->d_tile = config_value(net, "d_tile", 192);
  net->n_tile_layers = config_value(net, "n_tile_layers", 3);
  net->n_heads = config_value(net, "n_tile_heads", 6);
  net->n_mix = config_value(net, "n_mix", 4);
  net->cf_dim = config_value(net, "cf_dim", 4);
  net->hist_len = config_value(net, "hist_len", 6);
  net->use_unif = config_value(net, "use_unif_component", 0);
  const int db = net->d_board;
  const int dt = net->d_tile;
  if (net->n_blocks > MAX_BLOCKS || net->n_tile_layers > MAX_LAYERS ||
      net->hist_len > BELIEF_MAX_HIST || net->cf_dim > BELIEF_MAX_CF ||
      net->n_mix + net->use_unif >= BELIEF_MAX_MIX || dt % net->n_heads != 0 ||
      db % 8 != 0) {
    belief_net_free(net);
    *error = "the network is larger than this build supports";
    return NULL;
  }
  char name[128];
  net->tile_board_emb = need(net, "tile_board_emb.weight", 28 * 24, error);
  net->bonus_emb = need(net, "bonus_emb.weight", 5 * 8, error);
  net->bonus_types = need(net, "bonus_types", BELIEF_SQUARES, error);
  net->stem_w = need(net, "board_stem.0.weight", db * 34 * 9, error);
  net->stem_gn_w = need(net, "board_stem.1.weight", db, error);
  net->stem_gn_b = need(net, "board_stem.1.bias", db, error);
  for (int i = 0; i < net->n_blocks; i++) {
#define GET(field, suffix, size)                                               \
  (void)snprintf(name, sizeof(name), "board_blocks.%d.%s", i, suffix);         \
  net->block[i].field = need(net, name, size, error)
    GET(c1, "conv1.weight", db * db * 9);
    GET(g1w, "gn1.weight", db);
    GET(g1b, "gn1.bias", db);
    GET(c2, "conv2.weight", db * db * 9);
    GET(g2w, "gn2.weight", db);
    GET(g2b, "gn2.bias", db);
#undef GET
  }
  net->hp0_w = need(net, "hist_proj.0.weight", dt * BELIEF_HIST_FEATS, error);
  net->hp0_b = need(net, "hist_proj.0.bias", dt, error);
  net->hp2_w = need(net, "hist_proj.2.weight", dt * dt, error);
  net->hp2_b = need(net, "hist_proj.2.bias", dt, error);
  net->hist_pos = need(net, "hist_pos", net->hist_len * dt, error);
  for (int i = 0; i < 2; i++) {
    load_attn(net, "hist_enc", i, dt, 2 * dt, &net->hist_layer[i], error);
  }
  const int glob_in = 2 * db + 2 * dt + BELIEF_SCALARS;
  net->gp0_w = need(net, "glob_proj.0.weight", dt * glob_in, error);
  net->gp0_b = need(net, "glob_proj.0.bias", dt, error);
  net->gp_ln_w = need(net, "glob_proj.1.weight", dt, error);
  net->gp_ln_b = need(net, "glob_proj.1.bias", dt, error);
  net->gp3_w = need(net, "glob_proj.3.weight", dt * dt, error);
  net->gp3_b = need(net, "glob_proj.3.bias", dt, error);
  net->tile_id_emb = need(net, "tile_id_emb.weight", BELIEF_TILES * 32, error);
  const int tile_in = 32 + 5 + net->cf_dim + dt;
  net->ts_w = need(net, "tile_stem.0.weight", dt * tile_in, error);
  net->ts_b = need(net, "tile_stem.0.bias", dt, error);
  net->ts_ln_w = need(net, "tile_stem.1.weight", dt, error);
  net->ts_ln_b = need(net, "tile_stem.1.bias", dt, error);
  for (int i = 0; i < net->n_tile_layers; i++) {
    load_attn(net, "tile_enc", i, dt, 3 * dt, &net->tile_layer[i], error);
  }
  net->tn_w = need(net, "tile_norm.weight", dt, error);
  net->tn_b = need(net, "tile_norm.bias", dt, error);
  const int heads = net->n_mix * (BELIEF_MAX_KEEP + 1);
  net->pi_w =
      need(net, "pi_head.weight", (net->n_mix + net->use_unif) * dt, error);
  net->pi_b = need(net, "pi_head.bias", net->n_mix + net->use_unif, error);
  net->keep_w = need(net, "keep_head.weight", heads * dt, error);
  net->keep_b = need(net, "keep_head.bias", heads, error);
  net->exch_w = need(net, "exch_head.weight", heads * dt, error);
  net->exch_b = need(net, "exch_head.bias", heads, error);
  if (*error != NULL) {
    belief_net_free(net);
    return NULL;
  }
#if !COMPAT_CBLAS
  // Without a BLAS the convolutions run by Winograd's method, on weights
  // transformed here once.
  net->prepared =
      malloc_or_die(sizeof(float) *
                    (nnk_winograd_weights(34, db) +
                     2 * (size_t)net->n_blocks * nnk_winograd_weights(db, db)));
  float *next = net->prepared;
  net->stem_w = prepare_conv(net->stem_w, &next, 34, db);
  for (int i = 0; i < net->n_blocks; i++) {
    net->block[i].c1 = prepare_conv(net->block[i].c1, &next, db, db);
    net->block[i].c2 = prepare_conv(net->block[i].c2, &next, db, db);
  }
#endif
  return net;
}

int belief_net_hist_len(const BeliefNet *net) { return net->hist_len; }
int belief_net_cf_dim(const BeliefNet *net) { return net->cf_dim; }

// ---------------------------------------------------------------- layers

#if COMPAT_CBLAS
// c[m x n] = a[m x k] * b[k x n], row-major.
static void mat_mul(const float *a, const float *b, float *c, int m, int k,
                    int n) {
  compat_cblas_sgemm(false, m, n, k, 1.0F, a, k, b, n, 0.0F, c, n);
}
#endif

// y[rows x out] = x[rows x in] * w^T + bias, with w[out x in].
static void linear(const float *x, const float *w, const float *bias, float *y,
                   int rows, int in, int out) {
#if COMPAT_CBLAS
  compat_cblas_sgemm(true, rows, out, in, 1.0F, x, in, w, in, 0.0F, y, out);
  for (int r = 0; r < rows; r++) {
    for (int o = 0; o < out; o++) {
      y[(size_t)r * out + o] += bias[o];
    }
  }
#else
  nnk_linear_wt(x, w, bias, y, rows, in, out);
#endif
}

// 3x3 convolution with padding 1 and no bias over the board, by unfolding
// the input into columns. x[ch_in][225], w[ch_out][ch_in*9], y[ch_out][225].
static void conv3x3(const float *x, const float *w, float *y, float *cols,
                    int ch_in, int ch_out) {
#if !COMPAT_CBLAS
  nnk_winograd_conv3x3(x, w, y, cols, ch_in, ch_out, BOARD_DIM_, BOARD_DIM_);
#else
  for (int c = 0; c < ch_in; c++) {
    const float *plane = x + (size_t)c * BELIEF_SQUARES;
    for (int ky = 0; ky < 3; ky++) {
      for (int kx = 0; kx < 3; kx++) {
        float *col = cols + (size_t)(c * 9 + ky * 3 + kx) * BELIEF_SQUARES;
        for (int r = 0; r < BOARD_DIM_; r++) {
          const int sr = r + ky - 1;
          for (int q = 0; q < BOARD_DIM_; q++) {
            const int sq = q + kx - 1;
            col[r * BOARD_DIM_ + q] =
                (sr < 0 || sr >= BOARD_DIM_ || sq < 0 || sq >= BOARD_DIM_)
                    ? 0.0F
                    : plane[sr * BOARD_DIM_ + sq];
          }
        }
      }
    }
  }
  mat_mul(w, cols, y, ch_out, ch_in * 9, BELIEF_SQUARES);
#endif
}

// One pre-norm transformer layer over n tokens of width d, in place.
// tmp needs n * (4 * d + d_ff) floats.
static void attn_layer(const Attn *a, float *x, float *tmp, int n, int d,
                       int heads) {
  float *normed = tmp;
  float *qkv = normed + (size_t)n * d;
  float *mixed = qkv + (size_t)n * 3 * d;
  float *hidden = normed + (size_t)n * d; // reuses qkv and mixed afterwards
  float scores[MAX_TOKENS * MAX_TOKENS];
  nnk_layer_norm(x, a->n1_w, a->n1_b, normed, n, d);
  linear(normed, a->in_w, a->in_b, qkv, n, d, 3 * d);
  nnk_attention(qkv, n, d, heads, mixed, scores);
  linear(mixed, a->out_w, a->out_b, normed, n, d, d);
  for (int i = 0; i < n * d; i++) {
    x[i] += normed[i];
  }
  nnk_layer_norm(x, a->n2_w, a->n2_b, normed, n, d);
  linear(normed, a->l1_w, a->l1_b, hidden, n, d, a->d_ff);
  nnk_gelu(hidden, hidden, (size_t)n * (size_t)a->d_ff);
  linear(hidden, a->l2_w, a->l2_b, normed, n, a->d_ff, d);
  for (int i = 0; i < n * d; i++) {
    x[i] += normed[i];
  }
}

// ---------------------------------------------------------------- forward

void belief_net_forward(const BeliefNet *net, const BeliefNetInput *in,
                        BeliefNetOutput *out) {
  const int db = net->d_board;
  const int dt = net->d_tile;
  const int ch_max = db > 34 ? db : 34;
  const size_t plane = BELIEF_SQUARES;
#if COMPAT_CBLAS
  const size_t work = (size_t)ch_max * 9 * plane;
#else
  const size_t work = nnk_winograd_work(ch_max, ch_max, BOARD_DIM_, BOARD_DIM_);
#endif
  float *x = malloc_or_die(sizeof(float) * (3 * (size_t)ch_max * plane + work));
  float *h = x + (size_t)ch_max * plane;
  float *h2 = h + (size_t)ch_max * plane;
  float *cols = h2 + (size_t)ch_max * plane;

  // Board: tile embedding (24), premium-square embedding (8), blank, newly
  // placed.
  for (int sq = 0; sq < BELIEF_SQUARES; sq++) {
    const float *te = net->tile_board_emb + (size_t)in->board_tiles[sq] * 24;
    const float *be =
        net->bonus_emb + (size_t)lroundf(net->bonus_types[sq]) * 8;
    for (int c = 0; c < 24; c++) {
      x[(size_t)c * plane + sq] = te[c];
    }
    for (int c = 0; c < 8; c++) {
      x[(size_t)(24 + c) * plane + sq] = be[c];
    }
    x[(size_t)32 * plane + sq] = (float)in->board_is_blank[sq];
    x[(size_t)33 * plane + sq] = (float)in->last_placed[sq];
  }
  conv3x3(x, net->stem_w, h, cols, 34, db);
  nnk_group_norm(h, net->stem_gn_w, net->stem_gn_b, 8, db, BELIEF_SQUARES);
  nnk_silu(h, x, (size_t)db * plane);
  for (int blk = 0; blk < net->n_blocks; blk++) {
    conv3x3(x, net->block[blk].c1, h, cols, db, db);
    nnk_group_norm(h, net->block[blk].g1w, net->block[blk].g1b, 8, db,
                   BELIEF_SQUARES);
    nnk_silu(h, h, (size_t)db * plane);
    conv3x3(h, net->block[blk].c2, h2, cols, db, db);
    nnk_group_norm(h2, net->block[blk].g2w, net->block[blk].g2b, 8, db,
                   BELIEF_SQUARES);
    for (size_t i = 0; i < (size_t)db * plane; i++) {
      x[i] += h2[i];
    }
    nnk_silu(x, x, (size_t)db * plane);
  }

  // Global context: board mean and max, history, scalars.
  const int glob_in = 2 * db + 2 * dt + BELIEF_SCALARS;
  float *gin = malloc_or_die(sizeof(float) * (size_t)(glob_in + 3 * dt));
  float *glob = gin + glob_in;
  float *gtmp = glob + dt;
  for (int c = 0; c < db; c++) {
    const float *p = x + (size_t)c * plane;
    float sum = 0.0F;
    float top = p[0];
    for (int i = 0; i < BELIEF_SQUARES; i++) {
      sum += p[i];
      if (p[i] > top) {
        top = p[i];
      }
    }
    gin[c] = sum / BELIEF_SQUARES;
    gin[db + c] = top;
  }
  const int hl = net->hist_len;
  const int n_tok = BELIEF_TILES > hl ? BELIEF_TILES : hl;
  float *tok =
      malloc_or_die(sizeof(float) * (size_t)n_tok * (size_t)(8 * dt + 256));
  float *tmp = tok + (size_t)n_tok * dt;
  linear(in->hist, net->hp0_w, net->hp0_b, tmp, hl, BELIEF_HIST_FEATS, dt);
  nnk_silu(tmp, tmp, (size_t)hl * (size_t)dt);
  linear(tmp, net->hp2_w, net->hp2_b, tok, hl, dt, dt);
  for (int i = 0; i < hl * dt; i++) {
    tok[i] += net->hist_pos[i];
  }
  for (int l = 0; l < 2; l++) {
    attn_layer(&net->hist_layer[l], tok, tmp, hl, dt, net->n_heads);
  }
  for (int e = 0; e < dt; e++) {
    float sum = 0.0F;
    for (int i = 0; i < hl; i++) {
      sum += tok[(size_t)i * dt + e];
    }
    gin[2 * db + e] = tok[e];
    gin[2 * db + dt + e] = sum / (float)hl;
  }
  memcpy(gin + (size_t)2 * db + (size_t)2 * dt, in->scalars,
         sizeof(float) * BELIEF_SCALARS);
  linear(gin, net->gp0_w, net->gp0_b, gtmp, 1, glob_in, dt);
  nnk_layer_norm(gtmp, net->gp_ln_w, net->gp_ln_b, gtmp + dt, 1, dt);
  nnk_silu(gtmp + dt, gtmp + dt, (size_t)dt);
  linear(gtmp + dt, net->gp3_w, net->gp3_b, glob, 1, dt, dt);

  // One token for each tile type.
  const int cf_dim = net->cf_dim;
  const int tile_in = 32 + 5 + cf_dim + dt;
  float *tin = malloc_or_die(sizeof(float) * (size_t)BELIEF_TILES * tile_in);
  int unseen_total = 0;
  for (int t = 0; t < BELIEF_TILES; t++) {
    unseen_total += in->unseen[t];
  }
  if (unseen_total < 1) {
    unseen_total = 1;
  }
  for (int t = 0; t < BELIEF_TILES; t++) {
    float *row = tin + (size_t)t * tile_in;
    memcpy(row, net->tile_id_emb + (size_t)t * 32, sizeof(float) * 32);
    float placed_sum = 0.0F;
    for (int i = 0; i < hl; i++) {
      placed_sum += in->hist[i * BELIEF_HIST_FEATS + 9 + t];
    }
    row[32] = (float)in->unseen[t] / 12.0F;
    row[33] = (float)in->unseen[t] / (float)unseen_total;
    row[34] = (float)in->my_rack[t] / 7.0F;
    row[35] = in->hist[9 + t];
    row[36] = placed_sum > 1.0F ? 1.0F : placed_sum;
    for (int c = 0; c < cf_dim; c++) {
      row[37 + c] = in->cf[t * cf_dim + c];
    }
    memcpy(row + 37 + cf_dim, glob, sizeof(float) * dt);
  }
  linear(tin, net->ts_w, net->ts_b, tmp, BELIEF_TILES, tile_in, dt);
  nnk_layer_norm(tmp, net->ts_ln_w, net->ts_ln_b, tok, BELIEF_TILES, dt);
  nnk_silu(tok, tok, (size_t)BELIEF_TILES * (size_t)dt);
  for (int l = 0; l < net->n_tile_layers; l++) {
    attn_layer(&net->tile_layer[l], tok, tmp, BELIEF_TILES, dt, net->n_heads);
  }
  nnk_layer_norm(tok, net->tn_w, net->tn_b, tok, BELIEF_TILES, dt);

  // Heads.
  const int m_learned = net->n_mix;
  const int offset = net->use_unif ? 1 : 0;
  memset(out, 0, sizeof(*out));
  out->num_mix = m_learned + offset;
  for (int e = 0; e < dt; e++) {
    float sum = 0.0F;
    for (int t = 0; t < BELIEF_TILES; t++) {
      sum += tok[(size_t)t * dt + e];
    }
    gtmp[e] = sum / BELIEF_TILES + glob[e];
  }
  linear(gtmp, net->pi_w, net->pi_b, out->pi_logits, 1, dt, out->num_mix);
  const int width = m_learned * (BELIEF_MAX_KEEP + 1);
  for (int pass = 0; pass < 2; pass++) {
    linear(tok, pass == 0 ? net->keep_w : net->exch_w,
           pass == 0 ? net->keep_b : net->exch_b, tmp, BELIEF_TILES, dt, width);
    for (int t = 0; t < BELIEF_TILES; t++) {
      for (int m = 0; m < m_learned; m++) {
        const float *v =
            tmp + (size_t)t * width + (size_t)m * (BELIEF_MAX_KEEP + 1);
        float *dst =
            pass == 0 ? out->f_keep[m + offset][t] : out->f_exch[m + offset][t];
        for (int c = 0; c <= BELIEF_MAX_KEEP; c++) {
          dst[c] = v[c] - v[0];
        }
      }
    }
  }
  free(tin);
  free(tok);
  free(gin);
  free(x);
}

// ---------------------------------------------------------------- distribution

static const double NEG_INF = -1e300;

static double log_add(double a, double b) {
  if (a < b) {
    const double t = a;
    a = b;
    b = t;
  }
  if (b <= NEG_INF / 2) {
    return a;
  }
  return a + log1p(exp(b - a));
}

static double log_choose(int n, int k) {
  return lgamma(n + 1.0) - lgamma(k + 1.0) - lgamma(n - k + 1.0);
}

// prefix[m] from w[m]: the log of the total weight of tile types 0..t-1
// holding j tiles.
static void belief_dist_fill_prefix(BeliefDist *dist, int m) {
  for (int j = 0; j <= BELIEF_MAX_KEEP; j++) {
    dist->prefix[m][0][j] = j == 0 ? 0.0 : NEG_INF;
  }
  for (int t = 0; t < BELIEF_TILES; t++) {
    for (int j = 0; j <= BELIEF_MAX_KEEP; j++) {
      double acc = NEG_INF;
      for (int c = 0; c <= j; c++) {
        if (dist->w[m][t][c] > NEG_INF / 2 &&
            dist->prefix[m][t][j - c] > NEG_INF / 2) {
          acc = log_add(acc, dist->prefix[m][t][j - c] + dist->w[m][t][c]);
        }
      }
      dist->prefix[m][t + 1][j] = acc;
    }
  }
}

int belief_dist_prepare(
    BeliefDist *dist, const BeliefNetOutput *out,
    const float f[BELIEF_MAX_MIX][BELIEF_TILES][BELIEF_MAX_KEEP + 1],
    const uint8_t unseen[BELIEF_TILES], int keep, double uniform_weight) {
  int total = 0;
  for (int t = 0; t < BELIEF_TILES; t++) {
    total += unseen[t];
  }
  if (keep < 0 || keep > BELIEF_MAX_KEEP || keep > total) {
    return 0;
  }
  // The hedge is one more component with zero potentials, kept last.
  const int learned = out->num_mix;
  dist->keep = keep;
  dist->num_mix = learned + 1;
  memcpy(dist->unseen, unseen, BELIEF_TILES);
  double top = out->pi_logits[0];
  for (int m = 1; m < learned; m++) {
    if (out->pi_logits[m] > top) {
      top = out->pi_logits[m];
    }
  }
  double sum = 0.0;
  for (int m = 0; m < learned; m++) {
    dist->pi[m] = exp(out->pi_logits[m] - top);
    sum += dist->pi[m];
  }
  for (int m = 0; m < learned; m++) {
    dist->pi[m] = (1.0 - uniform_weight) * dist->pi[m] / sum;
  }
  dist->pi[learned] = uniform_weight;
  for (int m = 0; m < dist->num_mix; m++) {
    for (int t = 0; t < BELIEF_TILES; t++) {
      for (int c = 0; c <= BELIEF_MAX_KEEP; c++) {
        dist->w[m][t][c] = (c > unseen[t] || c > keep)
                               ? NEG_INF
                               : log_choose(unseen[t], c) +
                                     (m < learned ? (double)f[m][t][c] : 0.0);
      }
    }
    belief_dist_fill_prefix(dist, m);
  }
  return 1;
}

int belief_dist_require(BeliefDist *dist,
                        const uint8_t at_least[BELIEF_TILES]) {
  double log_mass[BELIEF_MAX_MIX];
  double top = NEG_INF;
  for (int m = 0; m < dist->num_mix; m++) {
    const double log_z = dist->prefix[m][BELIEF_TILES][dist->keep];
    for (int t = 0; t < BELIEF_TILES; t++) {
      for (int c = 0; c < at_least[t] && c <= BELIEF_MAX_KEEP; c++) {
        dist->w[m][t][c] = NEG_INF;
      }
    }
    belief_dist_fill_prefix(dist, m);
    // The component's chance that its outcome holds the tiles: its new total
    // weight over its old.
    const double log_z_required = dist->prefix[m][BELIEF_TILES][dist->keep];
    log_mass[m] =
        dist->pi[m] > 0.0 && log_z > NEG_INF / 2 && log_z_required > NEG_INF / 2
            ? log(dist->pi[m]) + log_z_required - log_z
            : NEG_INF;
    if (log_mass[m] > top) {
      top = log_mass[m];
    }
  }
  if (top <= NEG_INF / 2) {
    return 0;
  }
  double sum = 0.0;
  for (int m = 0; m < dist->num_mix; m++) {
    dist->pi[m] = log_mass[m] > NEG_INF / 2 ? exp(log_mass[m] - top) : 0.0;
    sum += dist->pi[m];
  }
  for (int m = 0; m < dist->num_mix; m++) {
    dist->pi[m] /= sum;
  }
  return 1;
}

void belief_dist_marginals(const BeliefDist *dist, double mean[BELIEF_TILES],
                           double present[BELIEF_TILES]) {
  const int keep = dist->keep;
  for (int t = 0; t < BELIEF_TILES; t++) {
    mean[t] = 0.0;
    present[t] = 0.0;
  }
  for (int m = 0; m < dist->num_mix; m++) {
    // suffix[t][j]: log of the total weight of tile types t..26 holding j.
    double suffix[BELIEF_TILES + 1][BELIEF_MAX_KEEP + 1];
    for (int j = 0; j <= BELIEF_MAX_KEEP; j++) {
      suffix[BELIEF_TILES][j] = j == 0 ? 0.0 : NEG_INF;
    }
    for (int t = BELIEF_TILES - 1; t >= 0; t--) {
      for (int j = 0; j <= BELIEF_MAX_KEEP; j++) {
        double acc = NEG_INF;
        for (int c = 0; c <= j; c++) {
          if (dist->w[m][t][c] > NEG_INF / 2 &&
              suffix[t + 1][j - c] > NEG_INF / 2) {
            acc = log_add(acc, suffix[t + 1][j - c] + dist->w[m][t][c]);
          }
        }
        suffix[t][j] = acc;
      }
    }
    const double log_z = dist->prefix[m][BELIEF_TILES][keep];
    if (log_z <= NEG_INF / 2) {
      continue;
    }
    for (int t = 0; t < BELIEF_TILES; t++) {
      for (int c = 1; c <= keep; c++) {
        if (dist->w[m][t][c] <= NEG_INF / 2) {
          continue;
        }
        double acc = NEG_INF;
        for (int before = 0; before + c <= keep; before++) {
          const double a = dist->prefix[m][t][before];
          const double b = suffix[t + 1][keep - before - c];
          if (a > NEG_INF / 2 && b > NEG_INF / 2) {
            acc = log_add(acc, a + b);
          }
        }
        if (acc > NEG_INF / 2) {
          const double p = dist->pi[m] * exp(acc + dist->w[m][t][c] - log_z);
          mean[t] += c * p;
          present[t] += p;
        }
      }
    }
  }
}

double belief_dist_log_prob(const BeliefDist *dist,
                            const uint8_t counts[BELIEF_TILES]) {
  double total = NEG_INF;
  for (int m = 0; m < dist->num_mix; m++) {
    double score = log(dist->pi[m]) - dist->prefix[m][BELIEF_TILES][dist->keep];
    for (int t = 0; t < BELIEF_TILES && score > NEG_INF / 2; t++) {
      score =
          counts[t] > BELIEF_MAX_KEEP || dist->w[m][t][counts[t]] <= NEG_INF / 2
              ? NEG_INF
              : score + dist->w[m][t][counts[t]];
    }
    if (score > NEG_INF / 2) {
      total = log_add(total, score);
    }
  }
  return total;
}

static double next_unit(uint64_t *state) {
  uint64_t x = *state;
  x ^= x << 13;
  x ^= x >> 7;
  x ^= x << 17;
  *state = x;
  return (double)(x >> 11) * (1.0 / 9007199254740992.0);
}

void belief_dist_sample(const BeliefDist *dist, uint64_t *rng,
                        uint8_t counts[BELIEF_TILES]) {
  memset(counts, 0, BELIEF_TILES);
  double u = next_unit(rng);
  int m = dist->num_mix - 1;
  for (int i = 0; i < dist->num_mix; i++) {
    if (u < dist->pi[i]) {
      m = i;
      break;
    }
    u -= dist->pi[i];
  }
  int left = dist->keep;
  for (int t = BELIEF_TILES - 1; t >= 0 && left > 0; t--) {
    // P(count of t = c | types 0..t hold `left`) is in proportion to
    // prefix[t][left - c] * w[t][c].
    const double log_total = dist->prefix[m][t + 1][left];
    double r = next_unit(rng);
    int pick = 0;
    for (int c = 0; c <= left; c++) {
      if (dist->w[m][t][c] <= NEG_INF / 2 ||
          dist->prefix[m][t][left - c] <= NEG_INF / 2) {
        continue;
      }
      const double p =
          exp(dist->prefix[m][t][left - c] + dist->w[m][t][c] - log_total);
      pick = c;
      if (r < p) {
        break;
      }
      r -= p;
    }
    counts[t] = (uint8_t)pick;
    left -= pick;
  }
}
