#include <cstdio>
#include <cstring>
#include <cstdint>
#include <cstdlib>
#include <climits>
#include <string>
#include <vector>
#include <list>
#include <unordered_map>

namespace {

const int BLOCK = 4096;
const int M = 48;              // max keys per node (leaf and internal)
const int LMIN = M / 2;        // min keys in non-root leaf
const int IMIN = M / 2;        // min keys in non-root internal node
const int64_t MAGIC = 0x42505432303939LL; // "BPT2099"-ish magic
const char* DBPATH = "data.db";

struct Key {
  char s[65];
  int v;
};

inline int cmpKey(const Key& a, const Key& b) {
  uint64_t x, y;
  memcpy(&x, a.s, 8);
  memcpy(&y, b.s, 8);
  x = __builtin_bswap64(x);
  y = __builtin_bswap64(y);
  if (x != y) return x < y ? -1 : 1;
  int c = strcmp(a.s, b.s);
  if (c) return c < 0 ? -1 : 1;
  if (a.v < b.v) return -1;
  if (a.v > b.v) return 1;
  return 0;
}

// Arrays are sized one larger than M to allow transient overflow before split.
struct Node {
  int leaf;   // reused as free-list "next" pointer when the block is free
  int n;
  int next;   // leaf chain link (0 = none)
  int child[M + 2];
  Key key[M + 1];
};

const size_t NODE_BYTES = sizeof(Node);

struct Header {
  int64_t magic;
  int root;       // 0 = empty tree
  int free_head;  // -1 = none
  int blocks;     // total blocks in file, block 0 is the header
};

struct Frame {
  Node nd;
  int id;
  bool dirty;
  int pin;
  std::list<int>::iterator li;
};

class Store {
public:
  FILE* f = nullptr;
  Header h{};
  bool hdrDirty = false;
  std::unordered_map<int, Frame*> mp;
  std::list<int> lru;  // block ids, front = most recently used
  static const size_t CAP = 6144;

  void open(const char* path) {
    f = fopen(path, "r+b");
    if (!f) {
      f = fopen(path, "w+b");
      h.magic = MAGIC;
      h.root = 0;
      h.free_head = -1;
      h.blocks = 1;
      writeHeader();
    } else {
      char buf[BLOCK];
      fseeko(f, 0, SEEK_SET);
      bool ok = fread(buf, 1, BLOCK, f) == BLOCK;
      if (ok) memcpy(&h, buf, sizeof(Header));
      if (!ok || h.magic != MAGIC || h.blocks < 1) {
        h.magic = MAGIC;
        h.root = 0;
        h.free_head = -1;
        h.blocks = 1;
        writeHeader();
      }
    }
    mp.reserve(2 * CAP);
  }

  void writeHeader() {
    char buf[BLOCK];
    memset(buf, 0, BLOCK);
    memcpy(buf, &h, sizeof(Header));
    fseeko(f, 0, SEEK_SET);
    fwrite(buf, 1, BLOCK, f);
    hdrDirty = false;
  }

  void readBlk(int id, void* dst) {
    char tmp[BLOCK];
    fseeko(f, (off_t)id * BLOCK, SEEK_SET);
    size_t r = fread(tmp, 1, BLOCK, f);
    if (r < BLOCK) memset(tmp + r, 0, BLOCK - r);
    memcpy(dst, tmp, NODE_BYTES);
  }

  void writeBlk(int id, const void* src) {
    char tmp[BLOCK];
    memset(tmp, 0, BLOCK);
    memcpy(tmp, src, NODE_BYTES);
    fseeko(f, (off_t)id * BLOCK, SEEK_SET);
    fwrite(tmp, 1, BLOCK, f);
  }

  Frame* get(int id) {
    auto it = mp.find(id);
    if (it != mp.end()) {
      Frame* fr = it->second;
      lru.erase(fr->li);
      lru.push_front(id);
      fr->li = lru.begin();
      fr->pin++;
      return fr;
    }
    if (mp.size() >= CAP) evictOne();
    Frame* fr = new Frame();
    fr->id = id;
    fr->dirty = false;
    fr->pin = 1;
    readBlk(id, &fr->nd);
    lru.push_front(id);
    fr->li = lru.begin();
    mp[id] = fr;
    return fr;
  }

  void evictOne() {
    for (auto it = lru.rbegin(); it != lru.rend(); ++it) {
      Frame* fr = mp[*it];
      if (fr->pin == 0) {
        if (fr->dirty) writeBlk(fr->id, &fr->nd);
        lru.erase(fr->li);
        mp.erase(fr->id);
        delete fr;
        return;
      }
    }
    // everything pinned: allow cache to exceed CAP (never happens in practice)
  }

  void unpin(Frame* fr) {
    if (fr && fr->pin > 0) fr->pin--;
  }

  Frame* alloc(int& outId) {
    int id;
    if (h.free_head != -1) {
      id = h.free_head;
      int nxt = -1;
      fseeko(f, (off_t)id * BLOCK, SEEK_SET);
      if (fread(&nxt, 1, 4, f) != 4) nxt = -1;
      h.free_head = nxt;
    } else {
      id = h.blocks++;
    }
    hdrDirty = true;
    if (mp.size() >= CAP) evictOne();
    Frame* fr = new Frame();
    fr->id = id;
    fr->dirty = true;
    fr->pin = 1;
    memset(&fr->nd, 0, sizeof(Node));
    lru.push_front(id);
    fr->li = lru.begin();
    mp[id] = fr;
    outId = id;
    return fr;
  }

  void freeBlk(int id) {
    auto it = mp.find(id);
    if (it != mp.end()) {
      Frame* fr = it->second;
      lru.erase(fr->li);
      mp.erase(it);
      delete fr;
    }
    char tmp[BLOCK];
    memset(tmp, 0, BLOCK);
    memcpy(tmp, &h.free_head, 4);
    fseeko(f, (off_t)id * BLOCK, SEEK_SET);
    fwrite(tmp, 1, BLOCK, f);
    h.free_head = id;
    hdrDirty = true;
  }

  void flush() {
    for (auto& kv : mp) {
      if (kv.second->dirty) {
        writeBlk(kv.first, &kv.second->nd);
        kv.second->dirty = false;
      }
    }
    if (hdrDirty) writeHeader();
    fflush(f);
  }

  void close() {
    flush();
    for (auto& kv : mp) delete kv.second;
    mp.clear();
    lru.clear();
    if (f) {
      fclose(f);
      f = nullptr;
    }
  }
};

struct PathEnt {
  Frame* fr;
  int id;
  int ci;  // child index taken from this node during descent
};

class BPT {
public:
  Store st;
  std::vector<PathEnt> path;

  void open(const char* p) {
    st.open(p);
    path.reserve(16);
  }
  void close() { st.close(); }

  static int lowerBound(Node& nd, const Key& k) {
    int lo = 0, hi = nd.n;
    while (lo < hi) {
      int mid = (lo + hi) >> 1;
      if (cmpKey(nd.key[mid], k) < 0) lo = mid + 1;
      else hi = mid;
    }
    return lo;
  }

  // number of keys <= k: index of the child to descend into
  static int childIndex(Node& nd, const Key& k) {
    int lo = 0, hi = nd.n;
    while (lo < hi) {
      int mid = (lo + hi) >> 1;
      if (cmpKey(nd.key[mid], k) <= 0) lo = mid + 1;
      else hi = mid;
    }
    return lo;
  }

  void unpinPath() {
    for (auto& p : path) st.unpin(p.fr);
    path.clear();
  }

  static Key makeKey(const char* s, int v) {
    Key k;
    memset(&k, 0, sizeof(Key));
    size_t l = strlen(s);
    if (l > 64) l = 64;
    memcpy(k.s, s, l);
    k.v = v;
    return k;
  }

  void find(const char* s, std::string& out) {
    if (st.h.root == 0) {
      out += "null\n";
      return;
    }
    Key k = makeKey(s, INT_MIN);
    Frame* lf = st.get(st.h.root);
    while (!lf->nd.leaf) {
      int i = childIndex(lf->nd, k);
      Frame* nx = st.get(lf->nd.child[i]);
      st.unpin(lf);
      lf = nx;
    }
    int i = lowerBound(lf->nd, k);
    bool any = false;
    bool stop = false;
    for (;;) {
      while (i < lf->nd.n) {
        if (strcmp(lf->nd.key[i].s, s) != 0) { stop = true; break; }
        if (any) out += ' ';
        out += std::to_string(lf->nd.key[i].v);
        any = true;
        i++;
      }
      if (stop) break;
      int nxt = lf->nd.next;
      if (nxt == 0) break;
      st.unpin(lf);
      lf = st.get(nxt);
      i = 0;
    }
    st.unpin(lf);
    if (!any) out += "null";
    out += '\n';
  }

  void insert(const char* s, int v) {
    Key k = makeKey(s, v);
    if (st.h.root == 0) {
      int rid;
      Frame* r = st.alloc(rid);
      r->nd.leaf = 1;
      r->nd.n = 1;
      r->nd.next = 0;
      r->nd.key[0] = k;
      st.h.root = rid;
      st.hdrDirty = true;
      st.unpin(r);
      return;
    }
    path.clear();
    Frame* cur = st.get(st.h.root);
    while (!cur->nd.leaf) {
      int i = childIndex(cur->nd, k);
      Frame* nx = st.get(cur->nd.child[i]);
      path.push_back({cur, 0, i});
      cur = nx;
    }
    Frame* leaf = cur;
    int pos = lowerBound(leaf->nd, k);
    if (pos < leaf->nd.n && cmpKey(leaf->nd.key[pos], k) == 0) {
      st.unpin(leaf);
      unpinPath();
      return;
    }
    memmove(&leaf->nd.key[pos + 1], &leaf->nd.key[pos],
            (leaf->nd.n - pos) * sizeof(Key));
    leaf->nd.key[pos] = k;
    leaf->nd.n++;
    leaf->dirty = true;
    if (leaf->nd.n <= M) {
      st.unpin(leaf);
      unpinPath();
      return;
    }
    // split leaf
    int rightId;
    Frame* right = st.alloc(rightId);
    right->nd.leaf = 1;
    int total = leaf->nd.n;      // M+1
    int ln = total / 2;
    int rn = total - ln;
    memcpy(&right->nd.key[0], &leaf->nd.key[ln], rn * sizeof(Key));
    right->nd.n = rn;
    leaf->nd.n = ln;
    right->nd.next = leaf->nd.next;
    leaf->nd.next = rightId;
    leaf->dirty = true;
    right->dirty = true;
    Key up = right->nd.key[0];
    st.unpin(leaf);
    st.unpin(right);
    insertUp(up, rightId);
  }

  // A child just split; `up` is the separator for new right sibling newChildId.
  void insertUp(Key up, int newChildId) {
    while (!path.empty()) {
      Frame* par = path.back().fr;
      int ci = path.back().ci;
      path.pop_back();
      memmove(&par->nd.key[ci + 1], &par->nd.key[ci],
              (par->nd.n - ci) * sizeof(Key));
      par->nd.key[ci] = up;
      memmove(&par->nd.child[ci + 2], &par->nd.child[ci + 1],
              (par->nd.n - ci) * sizeof(int));
      par->nd.child[ci + 1] = newChildId;
      par->nd.n++;
      par->dirty = true;
      if (par->nd.n <= M) {
        st.unpin(par);
        unpinPath();
        return;
      }
      // split internal node: total = M+1 keys, M+2 children
      int total = par->nd.n;
      int ln = (total - 1) / 2;
      Key mid = par->nd.key[ln];
      int rn = total - ln - 1;
      int rightId;
      Frame* right = st.alloc(rightId);
      right->nd.leaf = 0;
      memcpy(&right->nd.key[0], &par->nd.key[ln + 1], rn * sizeof(Key));
      memcpy(&right->nd.child[0], &par->nd.child[ln + 1], (rn + 1) * sizeof(int));
      right->nd.n = rn;
      par->nd.n = ln;
      par->dirty = true;
      right->dirty = true;
      st.unpin(par);
      st.unpin(right);
      up = mid;
      newChildId = rightId;
    }
    int rid;
    Frame* r = st.alloc(rid);
    r->nd.leaf = 0;
    r->nd.n = 1;
    r->nd.key[0] = up;
    r->nd.child[0] = st.h.root;
    r->nd.child[1] = newChildId;
    st.h.root = rid;
    st.hdrDirty = true;
    st.unpin(r);
  }

  void erase(const char* s, int v) {
    if (st.h.root == 0) return;
    Key k = makeKey(s, v);
    path.clear();
    Frame* cur = st.get(st.h.root);
    int curId = st.h.root;
    while (!cur->nd.leaf) {
      int i = childIndex(cur->nd, k);
      Frame* nx = st.get(cur->nd.child[i]);
      int nxId = cur->nd.child[i];
      path.push_back({cur, curId, i});
      cur = nx;
      curId = nxId;
    }
    Frame* leaf = cur;
    int leafId = curId;
    int pos = lowerBound(leaf->nd, k);
    if (pos >= leaf->nd.n || cmpKey(leaf->nd.key[pos], k) != 0) {
      st.unpin(leaf);
      unpinPath();
      return;
    }
    memmove(&leaf->nd.key[pos], &leaf->nd.key[pos + 1],
            (leaf->nd.n - pos - 1) * sizeof(Key));
    leaf->nd.n--;
    leaf->dirty = true;
    if (path.empty()) {
      // root leaf: allowed to go empty
      st.unpin(leaf);
      return;
    }
    if (leaf->nd.n >= LMIN) {
      st.unpin(leaf);
      unpinPath();
      return;
    }
    fixLeaf(leaf, leafId);
  }

  void fixLeaf(Frame* leaf, int leafId) {
    Frame* par = path.back().fr;
    int ci = path.back().ci;
    Frame* left = nullptr;
    Frame* right = nullptr;
    int leftId = 0, rightId = 0;
    if (ci > 0) {
      leftId = par->nd.child[ci - 1];
      left = st.get(leftId);
    }
    if (ci < par->nd.n) {
      rightId = par->nd.child[ci + 1];
      right = st.get(rightId);
    }
    if (left && left->nd.n > LMIN) {
      memmove(&leaf->nd.key[1], &leaf->nd.key[0], leaf->nd.n * sizeof(Key));
      leaf->nd.key[0] = left->nd.key[left->nd.n - 1];
      left->nd.n--;
      leaf->nd.n++;
      par->nd.key[ci - 1] = leaf->nd.key[0];
      leaf->dirty = left->dirty = par->dirty = true;
      st.unpin(leaf);
      st.unpin(left);
      if (right) st.unpin(right);
      unpinPath();
      return;
    }
    if (right && right->nd.n > LMIN) {
      leaf->nd.key[leaf->nd.n] = right->nd.key[0];
      leaf->nd.n++;
      memmove(&right->nd.key[0], &right->nd.key[1],
              (right->nd.n - 1) * sizeof(Key));
      right->nd.n--;
      par->nd.key[ci] = right->nd.key[0];
      leaf->dirty = right->dirty = par->dirty = true;
      st.unpin(leaf);
      st.unpin(right);
      if (left) st.unpin(left);
      unpinPath();
      return;
    }
    if (left) {
      memcpy(&left->nd.key[left->nd.n], &leaf->nd.key[0],
             leaf->nd.n * sizeof(Key));
      left->nd.n += leaf->nd.n;
      left->nd.next = leaf->nd.next;
      left->dirty = true;
      if (right) st.unpin(right);
      st.unpin(left);
      st.unpin(leaf);
      st.freeBlk(leafId);
      removeFromInternal(ci - 1);
    } else {
      memcpy(&leaf->nd.key[leaf->nd.n], &right->nd.key[0],
             right->nd.n * sizeof(Key));
      leaf->nd.n += right->nd.n;
      leaf->nd.next = right->nd.next;
      leaf->dirty = true;
      st.unpin(leaf);
      st.unpin(right);
      st.freeBlk(rightId);
      removeFromInternal(ci);
    }
  }

  // Remove key[keyIdx] and child[keyIdx+1] from path.back(), then rebalance up.
  void removeFromInternal(int keyIdx) {
    Frame* par = path.back().fr;
    int parId = path.back().id;
    path.pop_back();
    memmove(&par->nd.key[keyIdx], &par->nd.key[keyIdx + 1],
            (par->nd.n - keyIdx - 1) * sizeof(Key));
    memmove(&par->nd.child[keyIdx + 1], &par->nd.child[keyIdx + 2],
            (par->nd.n - keyIdx - 1) * sizeof(int));
    par->nd.n--;
    par->dirty = true;
    if (path.empty()) {
      // par is root
      if (par->nd.n == 0) {
        st.h.root = par->nd.child[0];
        st.hdrDirty = true;
        st.unpin(par);
        st.freeBlk(parId);
      } else {
        st.unpin(par);
      }
      return;
    }
    if (par->nd.n >= IMIN) {
      st.unpin(par);
      unpinPath();
      return;
    }
    fixInternal(par, parId);
  }

  void fixInternal(Frame* node, int nodeId) {
    Frame* par = path.back().fr;
    int ci = path.back().ci;
    Frame* left = nullptr;
    Frame* right = nullptr;
    int leftId = 0, rightId = 0;
    if (ci > 0) {
      leftId = par->nd.child[ci - 1];
      left = st.get(leftId);
    }
    if (ci < par->nd.n) {
      rightId = par->nd.child[ci + 1];
      right = st.get(rightId);
    }
    if (left && left->nd.n > IMIN) {
      memmove(&node->nd.key[1], &node->nd.key[0], node->nd.n * sizeof(Key));
      memmove(&node->nd.child[1], &node->nd.child[0],
              (node->nd.n + 1) * sizeof(int));
      node->nd.key[0] = par->nd.key[ci - 1];
      node->nd.child[0] = left->nd.child[left->nd.n];
      par->nd.key[ci - 1] = left->nd.key[left->nd.n - 1];
      left->nd.n--;
      node->nd.n++;
      node->dirty = left->dirty = par->dirty = true;
      st.unpin(node);
      st.unpin(left);
      if (right) st.unpin(right);
      unpinPath();
      return;
    }
    if (right && right->nd.n > IMIN) {
      node->nd.key[node->nd.n] = par->nd.key[ci];
      node->nd.child[node->nd.n + 1] = right->nd.child[0];
      node->nd.n++;
      par->nd.key[ci] = right->nd.key[0];
      memmove(&right->nd.key[0], &right->nd.key[1],
              (right->nd.n - 1) * sizeof(Key));
      memmove(&right->nd.child[0], &right->nd.child[1],
              right->nd.n * sizeof(int));
      right->nd.n--;
      node->dirty = right->dirty = par->dirty = true;
      st.unpin(node);
      st.unpin(right);
      if (left) st.unpin(left);
      unpinPath();
      return;
    }
    if (left) {
      left->nd.key[left->nd.n] = par->nd.key[ci - 1];
      memcpy(&left->nd.key[left->nd.n + 1], &node->nd.key[0],
             node->nd.n * sizeof(Key));
      memcpy(&left->nd.child[left->nd.n + 1], &node->nd.child[0],
             (node->nd.n + 1) * sizeof(int));
      left->nd.n += 1 + node->nd.n;
      left->dirty = true;
      if (right) st.unpin(right);
      st.unpin(left);
      st.unpin(node);
      st.freeBlk(nodeId);
      removeFromInternal(ci - 1);
    } else {
      node->nd.key[node->nd.n] = par->nd.key[ci];
      memcpy(&node->nd.key[node->nd.n + 1], &right->nd.key[0],
             right->nd.n * sizeof(Key));
      memcpy(&node->nd.child[node->nd.n + 1], &right->nd.child[0],
             (right->nd.n + 1) * sizeof(int));
      node->nd.n += 1 + right->nd.n;
      node->dirty = true;
      st.unpin(node);
      st.unpin(right);
      st.freeBlk(rightId);
      removeFromInternal(ci);
    }
  }
};

class Reader {
public:
  FILE* f;
  static const size_t SZ = 1 << 20;
  char buf[SZ];
  size_t pos = 0, len = 0;
  explicit Reader(FILE* fp) : f(fp) {}

  inline int gc() {
    if (pos >= len) {
      len = fread(buf, 1, SZ, f);
      pos = 0;
      if (len == 0) return -1;
    }
    return (unsigned char)buf[pos++];
  }

  static bool isSpace(int c) {
    return c == ' ' || c == '\n' || c == '\r' || c == '\t' || c == '\v' || c == '\f';
  }

  int token(char* out, int maxLen) {
    int c = gc();
    while (isSpace(c)) c = gc();
    if (c == -1) return -1;
    int i = 0;
    while (c != -1 && !isSpace(c)) {
      if (i < maxLen - 1) out[i++] = (char)c;
      c = gc();
    }
    out[i] = 0;
    return i;
  }

  bool readInt(long long& x) {
    int c = gc();
    while (isSpace(c)) c = gc();
    if (c == -1) return false;
    bool neg = false;
    if (c == '-') { neg = true; c = gc(); }
    else if (c == '+') { c = gc(); }
    long long v = 0;
    while (c >= '0' && c <= '9') {
      v = v * 10 + (c - '0');
      c = gc();
    }
    x = neg ? -v : v;
    return true;
  }
};

}  // namespace

int main() {
  BPT tree;
  tree.open(DBPATH);
  Reader rd(stdin);
  long long nll;
  if (!rd.readInt(nll)) {
    tree.close();
    return 0;
  }
  std::string out;
  out.reserve(1 << 22);
  char cmd[16];
  char idx[96];
  for (long long i = 0; i < nll; i++) {
    if (rd.token(cmd, sizeof(cmd)) < 0) break;
    char c = cmd[0];
    if (c == 'i') {
      long long v;
      rd.token(idx, sizeof(idx));
      rd.readInt(v);
      tree.insert(idx, (int)v);
    } else if (c == 'd') {
      long long v;
      rd.token(idx, sizeof(idx));
      rd.readInt(v);
      tree.erase(idx, (int)v);
    } else if (c == 'f') {
      rd.token(idx, sizeof(idx));
      tree.find(idx, out);
    }
    if (out.size() >= (1u << 22)) {
      fwrite(out.data(), 1, out.size(), stdout);
      out.clear();
    }
  }
  if (!out.empty()) fwrite(out.data(), 1, out.size(), stdout);
  tree.close();
  return 0;
}
