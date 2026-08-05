#!/usr/bin/env python3
import random
import sys

seed = int(sys.argv[1])
n = int(sys.argv[2])
mode = sys.argv[3] if len(sys.argv) > 3 else "mixed"
random.seed(seed)

ALPHA = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-."

alive = set()          # (idx, value) pairs currently present
idx_vals = {}          # idx -> set of values
idx_pool = []          # list of idx ever seen (may contain stale)
cmds = []

def rand_idx():
    if mode == "seq":
        return "key%08d" % random.randint(0, max(10, n // 3))
    if mode == "dup":
        return "dupidx%d" % random.randint(0, 9)
    if mode == "prefix":
        return "commonprefix" + str(random.randint(0, max(10, n // 10)))
    if mode == "long":
        return "".join(random.choice(ALPHA) for _ in range(64))
    # mixed
    l = random.randint(1, 64)
    return "".join(random.choice(ALPHA) for _ in range(l))

def rand_val():
    r = random.random()
    if r < 0.05:
        return -2147483648
    if r < 0.10:
        return 2147483647
    if r < 0.2:
        return random.randint(-100, 100)
    return random.randint(-2147483648, 2147483647)

def add_idx(idx):
    if idx not in idx_vals:
        idx_vals[idx] = set()
        idx_pool.append(idx)

count = 0
while count < n:
    r = random.random()
    if r < 0.45 or not alive:
        idx = rand_idx()
        v = rand_val()
        if (idx, v) in alive:
            continue
        alive.add((idx, v))
        add_idx(idx)
        idx_vals[idx].add(v)
        cmds.append("insert %s %d" % (idx, v))
    elif r < 0.72:
        if alive and random.random() < 0.85:
            idx, v = random.choice(tuple(alive)) if len(alive) < 500 else (None, None)
            if idx is None:
                idx = random.choice(idx_pool)
                if not idx_vals.get(idx):
                    idx = rand_idx()
                    v = rand_val()
                else:
                    v = random.choice(tuple(idx_vals[idx]))
            if (idx, v) in alive:
                alive.discard((idx, v))
                idx_vals[idx].discard(v)
        else:
            idx = rand_idx()
            v = rand_val()
        cmds.append("delete %s %d" % (idx, v))
    else:
        if idx_pool and random.random() < 0.75:
            idx = random.choice(idx_pool)
        else:
            idx = rand_idx()
        cmds.append("find %s" % idx)
    count += 1

sys.stdout.write("%d\n" % len(cmds))
sys.stdout.write("\n".join(cmds))
sys.stdout.write("\n")
