"""Export ZeroBerry's belief observer Q network (ZeroBerryQNet) to a flat binary file for the C port.
The format is the one export_belief.py writes:
magic 'ZBNW', u32 version, u32 n_tensors, then per tensor: u32 name_len, name bytes, u32 ndim, u32 dims[ndim], float32 data (little endian).
Config values are stored as tensors named 'cfg.<key>' with one element.
The state dict is the checkpoint's own 'model_state_dict', which is what NeuralQPolicy.from_checkpoint loads; it carries the
buffers bonus_types, tile_init_counts and tile_scores_norm, so the C port reads those from the file too.
usage: export_observer.py <checkpoint> <out.bin>"""
import struct, sys
import numpy as np, torch
ckpt, out = sys.argv[1], sys.argv[2]
p = torch.load(ckpt, map_location="cpu", weights_only=False)
sd = p["model_state_dict"]; cfg = p["model_config"]
items = [("cfg." + k, np.array([float(v)], dtype=np.float32)) for k, v in cfg.items() if isinstance(v, (int, float, bool))]
items += [(k, v.detach().cpu().numpy().astype(np.float32)) for k, v in sd.items()]
with open(out, "wb") as f:
    f.write(b"ZBNW"); f.write(struct.pack("<II", 1, len(items)))
    for name, arr in items:
        nb = name.encode(); f.write(struct.pack("<I", len(nb))); f.write(nb)
        f.write(struct.pack("<I", arr.ndim)); f.write(struct.pack("<%dI" % arr.ndim, *arr.shape)); f.write(np.ascontiguousarray(arr, dtype="<f4").tobytes())
print("wrote", out, len(items), "tensors", sum(a.size for _, a in items), "values; config", cfg)
