#!/usr/bin/env python3
# Adversarial workloads: strict ascending/descending inserts with ordered deletes.
import random
import sys

mode = sys.argv[1]
n_ins = int(sys.argv[2]) if len(sys.argv) > 2 else 200000
random.seed(7)

cmds = []
vals = {}
order = list(range(n_ins))
if mode == "desc":
    order = order[::-1]
for i in order:
    v = random.randint(-2**31, 2**31 - 1)
    vals[i] = v
    cmds.append("insert k%07d %d" % (i, v))
# interleave finds and ordered deletes (ascending: left-edge merges)
for i in range(0, n_ins, 4):
    cmds.append("find k%07d" % i)
    cmds.append("delete k%07d %d" % (i, vals[i]))
# delete the rest in ascending order too
for i in range(1, n_ins, 4):
    cmds.append("delete k%07d %d" % (i, vals[i]))
for i in range(0, n_ins, 997):
    cmds.append("find k%07d" % i)

sys.stdout.write("%d\n%s\n" % (len(cmds), "\n".join(cmds)))
