#!/usr/bin/env python3
"""Research only (lab/eqnet): fit a correction to static equity from
eqnetdata rows, and score it by how well it picks moves on held-out positions.

Each candidate's target is its sim equity less its static equity. Only
differences within a position matter (they decide the move), so targets and
predictions are centered per position. Positions are split by game.

Metrics on held-out positions, against the sim's values:
  regret   sim value of the sim's best candidate less that of the pick
  top1     how often the pick is the sim's best
  r2       share of the centered residual's variance explained

Usage: eqnet_fit.py [--save=weights.txt] data.txt [data2.txt ...]
"""
import sys

import numpy as np

B36 = "0123456789abcdefghijklmnopqrstuvwxyz"
VOWELS = [1, 5, 9, 15, 21]  # A E I O U in CSW24 machine letters (? = 0)


def counts(text):
    return np.array([B36.index(ch) for ch in text], dtype=np.float32)


def load(paths):
    pos_rows = {}
    cand = []
    for file_idx, path in enumerate(paths):
        with open(path) as handle:
            for line in handle:
                if line.startswith("P "):
                    p = line.split()
                    key = (file_idx, int(p[1]))
                    pos_rows[key] = dict(game=(file_idx, int(p[2])),
                                         turn=int(p[3]), bag=int(p[4]),
                                         margin=float(p[5]),
                                         board=int(p[6]),
                                         unseen=counts(p[7]),
                                         rack=counts(p[8]))
                elif line.startswith("C "):
                    bingo = None
                    if " B " in line:
                        line, bingo_text = line.split(" B ")
                        bingo = np.array(bingo_text.split(), dtype=np.float32)
                    head, feats = line.split(" F ")
                    hook = None
                    if " X " in feats:
                        feats, hook_text = feats.split(" X ")
                        hook = np.array(hook_text.split(), dtype=np.float32)
                    p = head.split()
                    key = (file_idx, int(p[1]))
                    cand.append((key, int(p[2]), float(p[3]), float(p[4]),
                                 float(p[5]), float(p[6]), int(p[7]),
                                 int(p[8]), float(p[9]), counts(p[10]),
                                 np.array(feats.split(), dtype=np.float32),
                                 hook, bingo))
    return pos_rows, cand


def build(pos_rows, cand):
    keys = sorted({c[0] for c in cand})
    index = {k: i for i, k in enumerate(keys)}
    n = len(cand)
    pid = np.array([index[c[0]] for c in cand])
    sim = np.array([c[2] for c in cand])
    win = np.array([c[4] for c in cand])
    static = np.array([c[5] for c in cand])
    score = np.array([c[6] for c in cand], dtype=np.float32)
    tiles = np.array([c[7] for c in cand], dtype=np.float32)
    klv = np.array([c[8] for c in cand], dtype=np.float32)
    leave = np.stack([c[9] for c in cand])
    pat = np.stack([c[10] for c in cand])
    other = static - score - klv  # PAT term and other adjustments
    bag = np.array([pos_rows[c[0]]["bag"] for c in cand], dtype=np.float32)
    margin = np.array([pos_rows[c[0]]["margin"] for c in cand],
                      dtype=np.float32)
    board = np.array([pos_rows[c[0]]["board"] for c in cand],
                     dtype=np.float32)
    unseen = np.stack([pos_rows[c[0]]["unseen"] for c in cand])
    game = np.array([hash(pos_rows[c[0]]["game"]) for c in cand])
    leave_size = leave.sum(1)
    vowels = leave[:, VOWELS].sum(1)
    unseen_total = unseen.sum(1)
    ctx = np.stack([score, tiles, klv, other, bag, bag - tiles,
                    margin + score, board + tiles, leave_size, vowels,
                    leave[:, 0], unseen_total,
                    unseen[:, VOWELS].sum(1) / np.maximum(unseen_total, 1)],
                   1)
    has_hook = all(c[11] is not None for c in cand)
    groups = {
        "context": ctx,
        "leave": leave,
        "unseen": unseen,
        "pat": np.log1p(np.maximum(pat, 0)) - np.log1p(np.maximum(-pat, 0)),
    }
    if has_hook:
        groups["hook"] = np.log1p(np.stack([c[11] for c in cand]))
    if all(c[12] is not None for c in cand):
        # The leave's pool shift, then 6 bingo-window features before the
        # move and 6 after (eqnet_bingo_features).
        groups["bingo"] = np.stack([c[12] for c in cand])
    return dict(pid=pid, sim=sim, win=win, static=static, game=game,
                groups=groups, npos=len(keys))


def center(values, pid, npos):
    sums = np.bincount(pid, weights=values, minlength=npos)
    cnt = np.bincount(pid, minlength=npos)
    return values - (sums / np.maximum(cnt, 1))[pid]


def center_cols(x, pid, npos):
    out = np.empty_like(x)
    cnt = np.maximum(np.bincount(pid, minlength=npos), 1)
    for col in range(x.shape[1]):
        out[:, col] = x[:, col] - (np.bincount(pid, weights=x[:, col],
                                               minlength=npos) / cnt)[pid]
    return out


def evaluate(pid, sim, pick_value, npos):
    order = np.lexsort((-pick_value, pid))
    first = np.ones(len(pid), bool)
    first[1:] = pid[order][1:] != pid[order][:-1]
    picked = order[first]
    best = np.full(npos, -np.inf)
    np.maximum.at(best, pid, sim)
    present = np.bincount(pid, minlength=npos) > 0
    regret = np.zeros(npos)
    regret[pid[picked]] = best[pid[picked]] - sim[picked]
    return regret


def ridge(xtr, ytr, xte, lam):
    mu, sd = xtr.mean(0), xtr.std(0) + 1e-6
    a = (xtr - mu) / sd
    w = np.linalg.solve(a.T @ a + lam * np.eye(a.shape[1]), a.T @ ytr)
    return ((xte - mu) / sd) @ w


def mlp(xtr, ytr, pid_tr, npos_tr, xte, hidden=(32, 32), epochs=30,
        lr=2e-3, l2=1e-5, seed=0, batch_pos=256, save=None):
    """A small clipped-ReLU MLP trained on within-position differences."""
    rng = np.random.default_rng(seed)
    mu, sd = xtr.mean(0), xtr.std(0) + 1e-6
    xtr = ((xtr - mu) / sd).astype(np.float32)
    xte = ((xte - mu) / sd).astype(np.float32)
    sizes = [xtr.shape[1], *hidden, 1]
    params = []
    for fan_in, fan_out in zip(sizes[:-1], sizes[1:]):
        params.append([rng.normal(0, np.sqrt(2 / fan_in), (fan_in, fan_out))
                       .astype(np.float32), np.zeros(fan_out, np.float32)])
    params[-1][0] *= 0.1
    m = [[np.zeros_like(w), np.zeros_like(b)] for w, b in params]
    v = [[np.zeros_like(w), np.zeros_like(b)] for w, b in params]
    step = 0
    order = np.argsort(pid_tr, kind="stable")
    starts = np.searchsorted(pid_tr[order], np.arange(npos_tr + 1))

    def forward(x):
        acts = [x]
        for layer, (w, b) in enumerate(params):
            z = acts[-1] @ w + b
            if layer < len(params) - 1:
                z = np.clip(z, 0, 1)  # clipped ReLU, as EQNET
            acts.append(z)
        return acts

    val_pos = rng.random(npos_tr) < 0.15
    val_rows = val_pos[pid_tr]
    val_new = np.unique(pid_tr[val_rows], return_inverse=True)[1]
    nval = int(val_pos.sum())
    best_loss, best_params = np.inf, None
    for _ in range(epochs):
        perm = rng.permutation(np.flatnonzero(~val_pos))
        for start in range(0, len(perm), batch_pos):
            chosen = perm[start:start + batch_pos]
            rows = np.concatenate([order[starts[p]:starts[p + 1]]
                                   for p in chosen])
            if len(rows) == 0:
                continue
            local = np.repeat(np.arange(len(chosen)),
                              starts[chosen + 1] - starts[chosen])
            acts = forward(xtr[rows])
            pred = acts[-1][:, 0]
            err = center(pred - ytr[rows], local, len(chosen))
            grad = (2 * err / len(rows))[:, None].astype(np.float32)
            grad = grad - 0  # centering's Jacobian is a projection; err is centered
            step += 1
            for layer in range(len(params) - 1, -1, -1):
                w, b = params[layer]
                gw = acts[layer].T @ grad + l2 * w
                gb = grad.sum(0)
                if layer > 0:
                    z = acts[layer]
                    grad = (grad @ w.T) * ((z > 0) & (z < 1))
                for idx, g in ((0, gw), (1, gb)):
                    m[layer][idx] = 0.9 * m[layer][idx] + 0.1 * g
                    v[layer][idx] = 0.999 * v[layer][idx] + 0.001 * g * g
                    mh = m[layer][idx] / (1 - 0.9 ** step)
                    vh = v[layer][idx] / (1 - 0.999 ** step)
                    params[layer][idx] -= lr * mh / (np.sqrt(vh) + 1e-8)
        val_pred = forward(xtr[val_rows])[-1][:, 0]
        val_loss = np.mean(center(val_pred - ytr[val_rows], val_new, nval) ** 2)
        if val_loss < best_loss:
            best_loss = val_loss
            best_params = [[w.copy(), b.copy()] for w, b in params]
    params[:] = best_params
    if save:
        with open(save, "w") as handle:
            handle.write(f"sizes {' '.join(map(str, sizes))}\n")
            handle.write("mu " + " ".join(f"{x:.6g}" for x in mu) + "\n")
            handle.write("sd " + " ".join(f"{x:.6g}" for x in sd) + "\n")
            for w, b in params:
                handle.write("w " + " ".join(f"{x:.6g}" for x in w.ravel())
                             + "\n")
                handle.write("b " + " ".join(f"{x:.6g}" for x in b) + "\n")
    return forward(xte)[-1][:, 0]


def main():
    save = None
    paths = []
    for arg in sys.argv[1:]:
        if arg.startswith("--save="):
            save = arg.split("=", 1)[1]
        else:
            paths.append(arg)
    pos_rows, cand = load(paths)
    d = build(pos_rows, cand)
    pid, sim, static = d["pid"], d["sim"], d["static"]
    target = sim - static
    games = np.unique(d["game"])
    rng = np.random.default_rng(1)
    test_games = set(rng.choice(games, size=len(games) // 5, replace=False))
    te = np.array([g in test_games for g in d["game"]])
    tr = ~te

    def remap(mask):
        old = pid[mask]
        uniq, new = np.unique(old, return_inverse=True)
        return new, len(uniq)

    pid_tr, npos_tr = remap(tr)
    pid_te, npos_te = remap(te)
    y_tr = center(target[tr], pid_tr, npos_tr)
    y_te = center(target[te], pid_te, npos_te)
    print(f"positions {d['npos']} candidates {len(pid)} "
          f"train {npos_tr} test {npos_te}")
    sd_resid = y_te.std()
    print(f"held-out centered residual sd {sd_resid:.3f} pts")

    base = evaluate(pid_te, sim[te], static[te], npos_te)

    def report(name, pred_te):
        reg = evaluate(pid_te, sim[te], static[te] + pred_te, npos_te)
        diff = reg - base
        se = diff.std(ddof=1) / np.sqrt(len(diff))
        r2 = 1 - np.var(y_te - center(pred_te, pid_te, npos_te)) / np.var(y_te)
        print(f"{name:34s} regret {reg.mean():6.3f}  vs static "
              f"{diff.mean():+6.3f} +/- {1.96 * se:.3f}  "
              f"top1 {(reg < 1e-9).mean():.3f}  r2 {r2:6.3f}")
        return reg.mean()

    report("static", np.zeros(te.sum()))
    sets = {
        "context": ["context"],
        "context+leave": ["context", "leave"],
        "context+leave+unseen": ["context", "leave", "unseen"],
        "pat": ["context", "pat"],
        "all": ["context", "leave", "unseen", "pat"],
    }
    if "hook" in d["groups"]:
        sets["hook"] = ["context", "hook"]
        sets["pat+hook"] = ["context", "pat", "hook"]
        sets["all+hook"] = ["context", "leave", "unseen", "pat", "hook"]
    for name, parts in sets.items():
        x = np.hstack([d["groups"][p] for p in parts]).astype(np.float32)
        xc_tr = center_cols(x[tr], pid_tr, npos_tr)
        xc_te = center_cols(x[te], pid_te, npos_te)
        report(f"linear {name}", ridge(xc_tr, y_tr, xc_te, 10.0))
        report(f"mlp {name}",
               mlp(x[tr], target[tr], pid_tr, npos_tr, x[te],
                   save=save if name == "all" else None))
    # A noise floor: the sim labels' own standard errors limit any model.


if __name__ == "__main__":
    main()
