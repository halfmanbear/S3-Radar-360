// In-memory stand-in for the Arduino LittleFS library (host tests only).
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace fs {

struct Node {
  std::vector<uint8_t> data;
  bool dir = false;
};

using Nodes = std::map<std::string, std::shared_ptr<Node>>;

class File {
 public:
  File() = default;
  File(const Nodes* nodes, std::string path, std::shared_ptr<Node> node)
      : nodes_(nodes), path_(std::move(path)), node_(std::move(node)) {
    const size_t slash = path_.rfind('/');
    name_ = path_.substr(slash + 1);
    if (node_->dir) {
      const std::string prefix = path_ + "/";
      for (const auto& [p, n] : *nodes_) {
        if (p.compare(0, prefix.size(), prefix) == 0 && p.find('/', prefix.size()) == std::string::npos) {
          listing_.push_back(p);
        }
      }
    }
  }
  explicit operator bool() const { return node_ != nullptr; }
  size_t read(uint8_t* buf, size_t n) {
    n = std::min(n, node_->data.size() - std::min(pos_, node_->data.size()));
    std::copy_n(node_->data.begin() + pos_, n, buf);
    pos_ += n;
    return n;
  }
  size_t write(const uint8_t* buf, size_t n) {
    node_->data.insert(node_->data.end(), buf, buf + n);
    return n;
  }
  bool seek(size_t pos) {
    pos_ = pos;
    return pos <= node_->data.size();
  }
  size_t size() const { return node_->data.size(); }
  void close() { node_.reset(); }
  bool isDirectory() const { return node_ && node_->dir; }
  const char* name() const { return name_.c_str(); }
  File openNextFile() {
    while (next_ < listing_.size()) {
      const std::string& p = listing_[next_++];
      const auto it = nodes_->find(p);
      if (it != nodes_->end()) return File(nodes_, p, it->second);
    }
    return File();
  }

 private:
  const Nodes* nodes_ = nullptr;
  std::string path_, name_;
  std::shared_ptr<Node> node_;
  size_t pos_ = 0;
  std::vector<std::string> listing_;
  size_t next_ = 0;
};

}  // namespace fs

class HostLittleFS {
 public:
  static constexpr size_t kBlock = 4096;
  size_t total = 64 * kBlock;
  bool mountable = true;
  bool mounted = false;
  fs::Nodes nodes;

  bool begin(bool format_on_fail, const char*, uint8_t, const char*) {
    formatted_on_fail = format_on_fail;
    mounted = mountable;
    return mounted;
  }
  void end() { mounted = false; }
  bool exists(const char* path) const { return nodes.count(path) != 0; }
  bool mkdir(const char* path) {
    auto node = std::make_shared<fs::Node>();
    node->dir = true;
    nodes[path] = node;
    return true;
  }
  bool remove(const char* path) {
    const auto it = nodes.find(path);
    if (it == nodes.end() || it->second->dir) return false;
    nodes.erase(it);
    return true;
  }
  bool rename(const char* from, const char* to) {
    const auto it = nodes.find(from);
    if (it == nodes.end() || nodes.count(to)) return false;
    nodes[to] = it->second;
    nodes.erase(from);
    return true;
  }
  fs::File open(const char* path, const char* mode = "r") {
    if (mode[0] == 'w') nodes[path] = std::make_shared<fs::Node>();
    const auto it = nodes.find(path);
    if (it == nodes.end()) return fs::File();
    return fs::File(&nodes, path, it->second);
  }
  size_t totalBytes() const { return total; }
  size_t usedBytes() const {
    size_t used = 2 * kBlock;  // superblocks
    for (const auto& [p, n] : nodes) used += kBlock + (n->data.size() + kBlock - 1) / kBlock * kBlock;
    return used;
  }
  bool formatted_on_fail = false;
};

extern HostLittleFS LittleFS;
