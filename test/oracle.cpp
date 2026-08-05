#include <bits/stdc++.h>
using namespace std;

int main() {
  int n;
  if (scanf("%d", &n) != 1) return 0;
  map<string, set<int>> mp;
  string out;
  out.reserve(1 << 22);
  char cmd[16], idx[256];
  for (int i = 0; i < n; i++) {
    if (scanf("%15s", cmd) != 1) break;
    if (cmd[0] == 'i') {
      long long v;
      scanf("%255s %lld", idx, &v);
      mp[idx].insert((int)v);
    } else if (cmd[0] == 'd') {
      long long v;
      scanf("%255s %lld", idx, &v);
      auto it = mp.find(idx);
      if (it != mp.end()) {
        it->second.erase((int)v);
        if (it->second.empty()) mp.erase(it);
      }
    } else if (cmd[0] == 'f') {
      scanf("%255s", idx);
      auto it = mp.find(idx);
      if (it == mp.end()) {
        out += "null";
      } else {
        bool first = true;
        for (int v : it->second) {
          if (!first) out += ' ';
          first = false;
          out += to_string(v);
        }
      }
      out += '\n';
    }
    if (out.size() >= (1u << 22)) {
      fwrite(out.data(), 1, out.size(), stdout);
      out.clear();
    }
  }
  if (!out.empty()) fwrite(out.data(), 1, out.size(), stdout);
  return 0;
}
