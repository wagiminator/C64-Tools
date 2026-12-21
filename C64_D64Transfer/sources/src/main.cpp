// C64 Disk Transfer: reads a floppy disk in a 1541 into a D64 image, writes D64 images to disks, formats
// disks and shows directories, with the DiskBuddy64, DiskMaster64 or DumpMaster64 of the C64 Collection.
#include "app.h"
#include "ui.h"
#include "petscii.h"
#include "d64edit.h"
#include "iecadapter.h"
#include "fwpanel.h"
#include "chprog.h"
#include "serialport.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <ctime>
#include <memory>
#include <thread>

namespace {

using S = std::string;
using iec::Bytes;
const S LQ = "\xE2\x80\x9C", RQ = "\xE2\x80\x9D";
const ImU32 C64_BLUE = IM_COL32(0x40, 0x31, 0x8D, 255), C64_LIGHT = IM_COL32(0x78, 0x69, 0xC4, 255);
enum Cell : uint8_t { IDLE, SKIP, BUSY, OK, ERR, VERIFIED };

S thousands(long long v) {
  S s = std::to_string(v < 0 ? -v : v), o;
  int n = 0;
  for (int i = (int)s.size() - 1; i >= 0; i--) { o.insert(o.begin(), s[i]); if (++n % 3 == 0 && i > 0) o.insert(o.begin(), ','); }
  return v < 0 ? "-" + o : o;
}
S nowText() { time_t t = time(nullptr); char b[16]; strftime(b, sizeof b, "%H:%M:%S", localtime(&t)); return b; }
int spt(int t) { return iec::sectorsPerTrack(t); }
int totalSectors(int tracks) { int n = 0; for (int t = 1; t <= tracks; t++) n += spt(t); return n; }
bool isFreeInBam(const uint8_t* bam, int t, int s) { return bam[4 * t + 1 + (s >> 3)] & (1 << (s & 7)); }

// sectors to transfer per track: all, or only those used in the BAM (tracks 1-35)
std::vector<std::vector<int>> plan(int tracks, const uint8_t* bam) {
  std::vector<std::vector<int>> l(tracks + 1);
  for (int t = 1; t <= tracks; t++)
    for (int s = 0; s < spt(t); s++) if (!bam || t > 35 || !isFreeInBam(bam, t, s)) l[t].push_back(s);
  return l;
}

struct Listing { Bytes name, id, dos; std::vector<d64e::Entry> entries; int blocksFree = 0; bool valid = false; };
struct LogLine { S time, text; bool err; };
struct Drive { int dev; S status; int magic; S model; bool supported; };

struct Transfer : app::Tool {
  std::unique_ptr<iec::Adapter> adapter;
  std::vector<sio::PortInfo> ports;
  std::vector<S> knownPorts;
  int portIdx = 0, kindPref = 0, devIdx = 0;
  bool busy = false;
  std::atomic<bool> cancel{ false };
  double lastPoll = -10;
  S driveInfo = "No drive checked yet.", driveStatus;
  // read
  int readTracks = 0; bool readBam = false, readErrInfo = true;
  Bytes image; S imageName; Listing result;
  // write
  Bytes writeImage; int writeTracks = 35; S writeName, writeInfo; bool writeBam = true, writeVerify = true;
  // format
  S fmtName = "NEW DISK", fmtId = "00"; int fmtTracks = 0; bool fmtBump = true, fmtClear = false, fmtVerify = false;
  // directory
  Listing dir;
  // progress
  int mapTracks = 35;
  std::vector<std::vector<uint8_t>> cells;
  S activity = "Connect an adapter to start."; bool activityErr = false;
  S stats;
  std::vector<LogLine> logLines; bool logScroll = false;
  FirmwarePanel fw;
  // test
  S argWrite; bool argDemo = false; bool argDone = false;

  // ---------------------------------------------------------------- setup
  void init() override {
    kindPref = (int)app::store::getNum("adapterKind", 0);
    devIdx = (int)app::store::getNum("device", 0);
    buildMap(35);
    fw.kinds = { "DiskBuddy64", "DiskMaster64", "DumpMaster64" };
    fw.log = [this](const S& t, bool e) { log(t, e); };
    fw.setBusy = [this](bool on) { busy = on; };
    fw.currentKind = [this]() { return adapter ? adapter->kind : S(); };
    fw.port = [this]() { return portPath(); };
    fw.release = [this]() { disconnect("Adapter disconnected for the firmware update."); };
    fw.enterBootloader = [this]() { if (adapter) adapter->bootloader(); };
    fw.flashCh55x = [](const S& kind, const std::vector<uint8_t>& img, const adapterfw::Log& log, const adapterfw::Progress& pr) {
      chprog::program(img, 3000, [kind](const S& chip) {
        if (chip != "CH552") throw chprog::Error("Found " + chip + ", but the " + kind + " firmware is made for the CH552.");
      }, log, pr);
    };
    fw.init();
    refreshPorts();
    if (!app::testMode()) autoConnect();
  }
  bool arg(const S& a, const S& v) override {
    if (a == "--write") { argWrite = v; return true; }
    if (a == "--demo") { argDemo = v != "0"; return true; }
    return false;
  }
  void drop(const S& p) override { if (!busy) chooseWriteFile(p); }
  bool canClose() override {
    if (!busy) return true;
    app::confirm("Quit during a transfer?", "The drive is still busy. Quit anyway?", "Quit", []() { app::quit(); });
    return false;
  }
  void log(const S& t, bool err = false) { logLines.push_back({ nowText(), t, err }); logScroll = true; app::wake(); }
  void act(const S& t, bool err = false) { activity = t; activityErr = err; if (err) log(t, true); }
  int device() const { return 8 + devIdx; }

  // ---------------------------------------------------------------- ports and connecting
  void refreshPorts() {
    S cur = portPath();
    ports.clear();
    for (auto& p : sio::list()) {
      bool ch340 = p.vid == adapterfw::CH340_VID && p.pid == adapterfw::CH340_PID, cdc = p.vid == iec::CDC_VID && p.pid == iec::CDC_PID;
      if (ch340 || cdc) ports.push_back(p);
    }
    if (ports.empty()) ports = sio::list();
    portIdx = 0;
    for (int i = 0; i < (int)ports.size(); i++) if (ports[i].path == cur) portIdx = i;
  }
  S portPath() const { return portIdx >= 0 && portIdx < (int)ports.size() ? ports[portIdx].path : S(); }
  static bool adapterPort(const sio::PortInfo& p) {
    return (p.vid == adapterfw::CH340_VID && p.pid == adapterfw::CH340_PID) || (p.vid == iec::CDC_VID && p.pid == iec::CDC_PID);
  }
  void connectPort(const S& path, bool quiet) {
    if (busy || adapter || path.empty()) return;
    busy = true;
    S pref = kindPref ? iec::ADAPTERS[kindPref - 1] : "";
    std::thread([this, path, pref, quiet]() {
      auto ad = std::make_unique<iec::Adapter>();
      S err;
      std::vector<Drive> found;
      try {
        ad->connect(path, pref);
        found = findDrivesWith(*ad);
      } catch (const std::exception& e) { err = e.what(); }
      iec::Adapter* raw = err.empty() ? ad.release() : nullptr;
      app::runOnMain([this, raw, err, quiet, found]() {
        busy = false;
        if (raw) {
          adapter.reset(raw);
          log(adapter->ident == adapter->kind ? "Found " + adapter->kind + ", firmware " + (adapter->version.empty() ? S("?") : adapter->version) + "."
                                              : "Using the adapter as " + adapter->kind + " (it answered " + LQ + (adapter->ident.empty() ? S("nothing") : adapter->ident) + RQ + ").");
          fw.select(adapter->kind);
          showDrives(found);
        } else if (!quiet) act(err, true);
      });
      app::wake();
    }).detach();
  }
  void autoConnect() {
    knownPorts.clear();
    for (auto& p : ports) knownPorts.push_back(p.path);
    for (int i = 0; i < (int)ports.size(); i++) if (adapterPort(ports[i])) { portIdx = i; connectPort(ports[i].path, true); break; }
  }
  void disconnect(const S& msg = "Adapter disconnected.") {
    if (!adapter) return;
    adapter->close();
    adapter.reset();
    driveInfo = "No drive checked yet."; driveStatus.clear();
    log(msg);
  }
  void tick() override {
    if (app::testMode()) return;
    double t = app::now();
    if (t - lastPoll < 2.0) { app::wakeAfter(2.0 - (t - lastPoll) + 0.01); return; }
    lastPoll = t;
    app::wakeAfter(2.05);
    if (busy || fw.running()) return;
    auto now = sio::list();
    std::vector<S> paths;
    for (auto& p : now) paths.push_back(p.path);
    if (adapter && std::find(paths.begin(), paths.end(), adapter->port.path()) == paths.end()) {
      adapter->close();
      adapter.reset();
      log("The adapter was unplugged.", true);
    }
    if (paths != knownPorts) {
      S added;
      for (auto& p : now) if (std::find(knownPorts.begin(), knownPorts.end(), p.path) == knownPorts.end() && adapterPort(p)) { added = p.path; break; }
      knownPorts = paths;
      refreshPorts();
      if (!adapter && !added.empty()) {
        for (int i = 0; i < (int)ports.size(); i++) if (ports[i].path == added) portIdx = i;
        connectPort(added, true);
      }
    }
  }

  // ---------------------------------------------------------------- drives
  static std::vector<Drive> findDrivesWith(iec::Adapter& a) {
    std::vector<Drive> found;
    for (int dev = 8; dev <= 11; dev++) {
      S st;
      if (!a.checkDevice(dev, st)) continue;
      int magic = a.detectDevice(dev);
      auto it = iec::DEVICES.find(magic);
      found.push_back({ dev, st, magic, it != iec::DEVICES.end() ? it->second : "Unknown drive", iec::SUPPORTED.count(magic) > 0 });
    }
    return found;
  }
  void showDrives(const std::vector<Drive>& found) {
    if (found.empty()) {
      driveInfo = "No drive found. Switch the drive on, check the cable and choose Find drives.";
      driveStatus.clear();
      act("Connected. No drive found yet.");
      return;
    }
    const Drive* pick = &found[0];
    for (auto& d : found) if (d.supported) { pick = &d; break; }
    devIdx = pick->dev - 8;
    driveInfo = pick->model + " as drive " + std::to_string(pick->dev);
    driveStatus = "Status: " + pick->status;
    for (auto& d : found) log("Drive " + std::to_string(d.dev) + ": " + d.model + (d.supported ? "" : " (not supported)") + ".");
    act(pick->supported ? "Ready: " + pick->model + " as drive " + std::to_string(pick->dev) + "."
                        : "Drive " + std::to_string(pick->dev) + " is a " + pick->model + ", which is not supported. Only 1541 drives work.", !pick->supported);
  }

  // ---------------------------------------------------------------- tasks in a worker thread
  // fn runs in the worker; errors end up in the activity line; the head goes back to track 18 after errors
  void task(std::function<void()> fn) {
    if (busy || !adapter) return;
    busy = true;
    cancel = false;
    iec::Adapter* ad = adapter.get();
    std::thread([this, fn, ad]() {
      S err;
      try { fn(); } catch (const std::exception& e) {
        err = e.what();
        try { ad->headToTrack18(); } catch (...) {}
      }
      ad->timeout = 1000;
      app::runOnMain([this, err]() { busy = false; if (!err.empty()) act(err, true); });
      app::wake();
    }).detach();
  }
  // helpers for the worker
  void post(std::function<void()> fn) { app::runOnMain(std::move(fn)); app::wake(); }
  void actW(const S& t, bool err = false) { post([this, t, err]() { act(t, err); }); }
  void logW(const S& t, bool err = false) { post([this, t, err]() { log(t, err); }); }
  void markW(int t, int s, Cell c) { post([this, t, s, c]() { if (t < (int)cells.size() && s < (int)cells[t].size()) cells[t][s] = c; }); }
  void markTrackW(int t, Cell c) { post([this, t, c]() { if (t < (int)cells.size()) std::fill(cells[t].begin(), cells[t].end(), c); }); }
  void statsW(int done, int total, int errors, double start) {
    S s = std::to_string(done) + " of " + std::to_string(total) + " sectors, " + std::to_string(errors) + (errors == 1 ? " error, " : " errors, ") + std::to_string((int)std::lround(app::now() - start)) + " s";
    post([this, s]() { stats = s; });
  }
  void buildMap(int tracks) {
    mapTracks = tracks;
    cells.assign(tracks + 1, {});
    for (int t = 1; t <= tracks; t++) cells[t].assign(spt(t), IDLE);
  }
  // check the drive and upload a fast routine into its memory (worker)
  void prepare(iec::Adapter& a, const S& code, int dev) {
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    a.port.flushInput();      // drop anything left over from an interrupted transfer
    S st;
    if (!a.checkDevice(dev, st)) throw iec::Error("No drive answers as device " + std::to_string(dev) + ". Is it switched on and connected?");
    actW("Uploading the fast loader to the drive\xE2\x80\xA6");
    if (!a.upload(code)) throw iec::Error("The fast loader could not be uploaded to the drive. Switch the drive off and on and try again.");
  }
  struct ReadResult { int done = 0, total = 0, errors = 0, stopped = 0; double seconds = 0; bool partial = false; S message; };
  // read the sectors in want; onBlock(t, s, data or nullptr, checksum error)
  ReadResult readSectors(iec::Adapter& a, int tracks, const std::vector<std::vector<int>>& want,
                         const std::function<void(int, int, const Bytes*, bool)>& onBlock, const S& text) {
    ReadResult r;
    for (int t = 1; t <= tracks; t++) r.total += (int)want[t].size();
    double start = app::now();
    for (int t = 1; t <= tracks; t++) {
      if (cancel) { r.stopped = t; break; }
      auto order = iec::sectorOrder(t, want[t]);
      if (order.empty()) continue;
      actW(text + ": track " + std::to_string(t) + " of " + std::to_string(tracks));
      if (!a.startRead(t, order)) throw iec::Error("The drive did not start reading track " + std::to_string(t) + ".");
      for (size_t i = 0; i < order.size(); i++) {
        int s = order[i];
        markW(t, s, BUSY);
        Bytes block;
        int g = a.getBlock(3000, block);
        if (g < 0) {
          // the adapter gives up on the rest of the track
          for (size_t k = i; k < order.size(); k++) { onBlock(t, order[k], nullptr, false); markW(t, order[k], ERR); r.errors++; }
          r.partial = true;
          r.message = "Track " + std::to_string(t) + ", sector " + std::to_string(s) + " could not be read; the transfer stopped there.";
          r.seconds = app::now() - start;
          return r;
        }
        if (g == 0) { r.errors++; markW(t, s, ERR); onBlock(t, s, nullptr, true); }
        else onBlock(t, s, &block, false);
        r.done++;
        statsW(r.done, r.total, r.errors, start);
      }
    }
    r.seconds = app::now() - start;
    return r;
  }

  // ---------------------------------------------------------------- read disk
  void readDisk() {
    int tracks = readTracks ? 40 : 35, dev = device();
    bool bamOnly = readBam, errInfo = readErrInfo;
    buildMap(tracks);
    stats.clear();
    iec::Adapter* ap = adapter.get();
    task([this, ap, tracks, dev, bamOnly, errInfo]() {
      iec::Adapter& a = *ap;
      prepare(a, "fastread", dev);
      int n = totalSectors(tracks);
      auto img = std::make_shared<Bytes>((size_t)n * 256, 0x01);
      for (size_t i = 0; i < img->size(); i += 256) (*img)[i] = 0x4B;
      auto errorInfo = std::make_shared<Bytes>(n, 0x01);
      Bytes bam;
      if (bamOnly) {
        actW("Reading the BAM\xE2\x80\xA6");
        if (!a.readBlock(18, 0, bam)) throw iec::Error("The BAM (track 18, sector 0) could not be read. Try again without " + LQ + "Only read sectors marked as used" + RQ + ".");
      }
      auto want = plan(tracks, bamOnly ? bam.data() : nullptr);
      for (int t = 1; t <= tracks; t++) for (int s = 0; s < spt(t); s++) if (std::find(want[t].begin(), want[t].end(), s) == want[t].end()) markW(t, s, SKIP);
      logW("Reading " + std::to_string(tracks) + " tracks from drive " + std::to_string(dev) + (bamOnly ? " (used sectors only)." : "."));
      auto r = readSectors(a, tracks, want, [this, img, errorInfo](int t, int s, const Bytes* data, bool checksum) {
        if (data) { std::copy(data->begin(), data->end(), img->begin() + iec::offsetOf(t, s)); markW(t, s, OK); }
        else (*errorInfo)[iec::offsetOf(t, s) / 256] = checksum ? 0x05 : 0x02;
      }, "Reading");
      a.headToTrack18();
      bool withErrors = r.errors > 0 && errInfo;
      Bytes out = *img;
      if (withErrors) out.insert(out.end(), errorInfo->begin(), errorInfo->end());
      post([this, out, r, withErrors]() {
        showResult(out);
        if (r.partial) act(r.message + " The image contains what was read so far.", true);
        else if (r.stopped) {
          act("Stopped before track " + std::to_string(r.stopped) + ". The image contains tracks 1 to " + std::to_string(r.stopped - 1) + ".");
          log("Reading stopped by you before track " + std::to_string(r.stopped) + ".");
        } else {
          act(r.errors ? "Done with " + std::to_string(r.errors) + " unreadable " + (r.errors == 1 ? "sector" : "sectors") + (withErrors ? " (marked in the error info)." : ".")
                       : "Done: " + std::to_string(r.done) + " sectors read in " + std::to_string((int)std::lround(r.seconds)) + " s.", r.errors > 0);
          log("Read " + std::to_string(r.done) + " sectors, " + std::to_string(r.errors) + (r.errors == 1 ? " error, " : " errors, ") + std::to_string((int)std::lround(r.seconds)) + " s.");
        }
      });
    });
  }
  static Listing listingOf(const Bytes& bytes) {
    Listing l;
    try {
      std::vector<S> notes;
      auto d = d64e::Disk::open(bytes, notes);
      l.name = d.name(); l.id = d.id(); l.dos = d.dosType(); l.entries = d.entries; l.blocksFree = d.blocksFree(); l.valid = true;
    } catch (...) {}
    return l;
  }
  void showResult(const Bytes& bytes) {
    image = bytes;
    result = listingOf(bytes);
    S name;
    if (result.valid) {
      S n = d64e::petsciiToText(result.name);
      for (unsigned char c : n) {
        char l = (char)tolower(c);
        if (isalnum((unsigned char)l) || l == '.' || l == '_' || l == '-') name += l;
        else if (!name.empty() && name.back() != '_') name += '_';
      }
      while (!name.empty() && (name.back() == '_' || name.back() == '.')) name.pop_back();
      while (!name.empty() && (name[0] == '_' || name[0] == '.')) name.erase(name.begin());
    }
    imageName = (name.empty() ? S("disk") : name) + ".d64";
  }
  void saveImage() {
    if (image.empty()) return;
    app::saveFile({ { "D64 disk image", "d64" } }, imageName, [this](S p) {
      if (p.empty()) return;
      if (app::extLower(p) != "d64") p += ".d64";
      if (app::writeFile(p, image.data(), image.size())) { log("Saved " + app::baseName(p) + "."); app::toast("Saved " + app::baseName(p) + "."); }
      else log(app::baseName(p) + " could not be saved.", true);
    }, "d64");
  }

  // ---------------------------------------------------------------- write disk
  void chooseWriteFile(const S& p) {
    Bytes b;
    S name = app::baseName(p);
    if (!app::readFile(p, b)) { act(LQ + name + RQ + " could not be read.", true); return; }
    int tracks = b.size() == 174848 || b.size() == 175531 ? 35 : b.size() == 196608 || b.size() == 197376 ? 40 : 0;
    if (!tracks) {
      writeImage.clear(); writeName = name;
      writeInfo = LQ + name + RQ + " cannot be written: it has " + thousands((long long)b.size()) + " bytes; only 35 and 40 track images can be written.";
      return;
    }
    writeImage.assign(b.begin(), b.begin() + (size_t)totalSectors(tracks) * 256);
    writeTracks = tracks; writeName = name;
    const uint8_t* bam = writeImage.data() + iec::offsetOf(18, 0);
    int used = 0;
    for (auto& l : plan(tracks, bam)) used += (int)l.size();
    writeInfo = std::to_string(tracks) + " tracks, disk name " + LQ + d64e::petsciiToText(Bytes(bam + 0x90, bam + 0xA0)) + RQ + ", " + std::to_string(used) + " sectors in use.";
  }
  void writeDialog() {
    app::openFile({ { "D64 disk images", "d64" }, { "All files", "*" } }, [this](std::vector<S> p) { if (!p.empty()) chooseWriteFile(p[0]); }, false, "write");
  }
  void writeDisk() {
    if (writeImage.empty()) return;
    app::confirm("Write the disk?", "Write " + LQ + writeName + RQ + " to the disk in drive " + std::to_string(device()) + "? Everything on that disk will be overwritten.", "Write", [this]() {
      Bytes img = writeImage;
      int tracks = writeTracks, dev = device();
      bool bamOnly = writeBam, verify = writeVerify;
      S name = writeName;
      buildMap(tracks);
      stats.clear();
      iec::Adapter* ap = adapter.get();
      task([this, ap, img, tracks, dev, bamOnly, verify, name]() {
        iec::Adapter& a = *ap;
        prepare(a, "fastwrite", dev);
        a.timeout = 4000;
        auto want = plan(tracks, bamOnly ? img.data() + iec::offsetOf(18, 0) : nullptr);
        for (int t = 1; t <= tracks; t++) for (int s = 0; s < spt(t); s++) if (std::find(want[t].begin(), want[t].end(), s) == want[t].end()) markW(t, s, SKIP);
        int total = 0, done = 0;
        for (int t = 1; t <= tracks; t++) total += (int)want[t].size();
        logW("Writing " + name + " to drive " + std::to_string(dev) + (bamOnly ? " (used sectors only)." : "."));
        double start = app::now();
        int stoppedAt = 0;
        for (int t = 1; t <= tracks; t++) {
          if (cancel) { stoppedAt = t; break; }
          auto order = iec::sectorOrder(t, want[t]);
          if (order.empty()) continue;
          actW("Writing: track " + std::to_string(t) + " of " + std::to_string(tracks));
          if (!a.startWrite(t, order)) throw iec::Error("The drive did not start writing track " + std::to_string(t) + ".");
          for (int s : order) {
            markW(t, s, BUSY);
            if (!a.sendBlock(iec::encodeBlock(img.data() + iec::offsetOf(t, s)))) {
              markW(t, s, ERR);
              throw iec::Error("Writing track " + std::to_string(t) + ", sector " + std::to_string(s) + " failed. Is the disk write-protected?");
            }
            markW(t, s, OK);
            statsW(++done, total, 0, start);
          }
          if (a.readByte(4000) != 0) {
            markTrackW(t, ERR);
            throw iec::Error("The drive reported an error while writing track " + std::to_string(t) + ". Is the disk write-protected or damaged?");
          }
        }
        a.timeout = 1000;
        a.headToTrack18();
        if (stoppedAt) { actW("Stopped before track " + std::to_string(stoppedAt) + ". The disk is only partly written.", true); return; }
        logW("Wrote " + std::to_string(done) + " sectors in " + std::to_string((int)std::lround(app::now() - start)) + " s.");
        if (!verify) { actW("Done: " + std::to_string(done) + " sectors written."); return; }
        // verify: read everything back and compare
        prepare(a, "fastread", dev);
        auto mismatches = std::make_shared<int>(0);
        auto r = readSectors(a, tracks, want, [this, img, mismatches](int t, int s, const Bytes* data, bool) {
          bool same = data && std::equal(data->begin(), data->end(), img.begin() + iec::offsetOf(t, s));
          if (!same) (*mismatches)++;
          markW(t, s, same ? VERIFIED : ERR);
        }, "Verifying");
        a.headToTrack18();
        if (r.partial) { actW("Written, but verifying failed: " + r.message, true); return; }
        if (r.stopped) { actW("Writing done; verifying stopped before track " + std::to_string(r.stopped) + "."); return; }
        if (*mismatches) actW("Written, but " + std::to_string(*mismatches) + (*mismatches == 1 ? " sector differs" : " sectors differ") + " when read back.", true);
        else { actW("Done: " + std::to_string(done) + " sectors written and verified."); logW("Verified without differences."); }
      });
    });
  }

  // ---------------------------------------------------------------- format
  static Bytes fmtPetscii(const S& text, size_t max) {
    S clean;
    for (char c : text) {
      char u = (char)toupper((unsigned char)c);
      if (u >= ' ' && u <= '_' && !strchr(",:\"*?=", u) && clean.size() < max) clean += u;
    }
    return d64e::textToPetscii(clean, clean.size());
  }
  void formatDisk() {
    Bytes name = fmtPetscii(fmtName, 16), id = fmtPetscii(fmtId, 2);
    if (name.empty() || id.size() != 2) { act("Enter a disk name and an ID of exactly 2 characters (no , : \" * ? =).", true); return; }
    app::confirm("Format the disk?", "Format the disk in drive " + std::to_string(device()) + "? Everything on that disk will be erased.", "Format", [this, name, id]() {
      int tracks = fmtTracks ? 40 : 35, dev = device();
      bool bump = fmtBump, clear = fmtClear, verify = fmtVerify;
      buildMap(tracks);
      stats.clear();
      iec::Adapter* ap = adapter.get();
      task([this, ap, tracks, dev, bump, clear, verify, name, id]() {
        iec::Adapter& a = *ap;
        prepare(a, "fastformat", dev);
        double start = app::now();
        logW("Formatting the disk in drive " + std::to_string(dev) + " as " + LQ + d64e::petsciiToText(name) + RQ + ", ID " + d64e::petsciiToText(id) + ", " + std::to_string(tracks) + " tracks.");
        actW("Formatting\xE2\x80\xA6");
        if (!a.startFormat(tracks, bump, clear, verify, name, id)) throw iec::Error("The drive did not start formatting.");
        for (int x = 0; x <= tracks; x++) {
          if (x > 0) markTrackW(x, BUSY);
          int r = a.readByte(20000);
          if (r != 0) {
            if (x > 0) markTrackW(x, ERR);
            throw iec::Error(r < 0 ? S("The drive stopped answering while formatting.") : "Formatting failed" + (x > 0 ? " on track " + std::to_string(x) : S()) + ". Is the disk write-protected?");
          }
          if (x > 0) {
            markTrackW(x, OK);
            actW("Formatting: track " + std::to_string(x) + " of " + std::to_string(tracks));
            S st = std::to_string(x) + " of " + std::to_string(tracks) + " tracks, " + std::to_string((int)std::lround(app::now() - start)) + " s";
            post([this, st]() { stats = st; });
          }
        }
        actW("Done: " + std::to_string(tracks) + " tracks formatted.");
        logW("Formatted " + std::to_string(tracks) + " tracks in " + std::to_string((int)std::lround(app::now() - start)) + " s.");
      });
    });
  }

  // ---------------------------------------------------------------- directory
  void readDirectory() {
    int dev = device();
    iec::Adapter* ap = adapter.get();
    task([this, ap, dev]() {
      iec::Adapter& a = *ap;
      prepare(a, "fastread", dev);
      actW("Reading the directory\xE2\x80\xA6");
      Bytes bam;
      if (!a.readBlock(18, 0, bam)) throw iec::Error("The BAM (track 18, sector 0) could not be read. Is there a formatted disk in the drive?");
      Listing l;
      int t = bam[0], s = bam[1];
      std::set<int> seen;
      while (t == 18 && s < spt(18) && !seen.count(s)) {
        seen.insert(s);
        Bytes block;
        if (!a.readBlock(t, s, block)) throw iec::Error("Directory sector 18/" + std::to_string(s) + " could not be read.");
        for (int i = 0; i < 8; i++) {
          int p = i * 32;
          if (!block[p + 2]) continue;
          d64e::Entry e;
          e.raw.assign(block.begin() + p, block.begin() + p + 32);
          e.type = block[p + 2]; e.name.assign(block.begin() + p + 5, block.begin() + p + 21); e.blocks = block[p + 30] | (block[p + 31] << 8);
          l.entries.push_back(e);
        }
        t = block[0]; s = block[1];
      }
      a.headToTrack18();
      int fr = 0;
      for (int k = 1; k <= 35; k++) if (k != 18) fr += bam[4 * k];
      l.name.assign(bam.begin() + 0x90, bam.begin() + 0xA0); l.id.assign(bam.begin() + 0xA2, bam.begin() + 0xA4); l.dos.assign(bam.begin() + 0xA5, bam.begin() + 0xA7);
      l.blocksFree = fr; l.valid = true;
      size_t n = l.entries.size();
      post([this, l, n, fr]() {
        dir = l;
        act("Directory read: " + std::to_string(n) + (n == 1 ? " entry, " : " entries, ") + std::to_string(fr) + " blocks free.");
      });
    });
  }

  void menuFile() override {
    if (ImGui::MenuItem("Choose image to write\xE2\x80\xA6", "Ctrl+O", false, !busy)) writeDialog();
    if (ImGui::MenuItem("Save read image\xE2\x80\xA6", "Ctrl+S", false, !image.empty())) saveImage();
    ImGui::Separator();
  }

  // ---------------------------------------------------------------- sidebar
  void sidebar() {
    const auto& th = app::theme();
    ui::beginSidebar(330);
    float w = ImGui::GetContentRegionAvail().x;
    bool ready = adapter && !busy;

    ui::section("Adapter", true);
    {
      ImDrawList* dl = ImGui::GetWindowDrawList();
      ImVec2 p = ImGui::GetCursorScreenPos();
      float r = ui::s(5), lh = ImGui::GetTextLineHeight();
      dl->AddCircleFilled(ImVec2(p.x + r, p.y + lh * 0.5f), r, busy ? th.warn : adapter ? th.ok : th.inkSoft);
      ImGui::Dummy(ImVec2(r * 2 + ui::s(4), lh));
      ImGui::SameLine();
      S st = adapter ? adapter->kind + " (firmware " + (adapter->version.empty() ? S("?") : adapter->version) + ")" : busy ? S("Busy\xE2\x80\xA6") : S("Not connected");
      ImGui::TextUnformatted(st.c_str());
    }
    ImGui::BeginDisabled(adapter != nullptr || busy);
    if (ui::combo("Adapter type", kindPref, { "Detect automatically", "DiskBuddy64", "DiskMaster64", "DumpMaster64" }, -1)) app::store::setNum("adapterKind", kindPref);
    ui::label("Port");
    std::vector<S> pl;
    for (auto& p : ports) pl.push_back(p.description.empty() ? p.path : p.path + "  \xC2\xB7  " + p.description);
    if (pl.empty()) pl.push_back("No serial port found");
    ImGui::SetNextItemWidth(w - ImGui::GetFrameHeight() - ImGui::GetStyle().ItemSpacing.x);
    if (ImGui::BeginCombo("##port", pl[std::min(portIdx, (int)pl.size() - 1)].c_str())) {
      for (int i = 0; i < (int)ports.size(); i++) if (ImGui::Selectable(pl[i].c_str(), i == portIdx)) portIdx = i;
      ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (ImGui::Button("\xE2\x86\xBB", ImVec2(ImGui::GetFrameHeight(), 0))) refreshPorts();
    ui::tooltip("Look for ports again");
    ImGui::EndDisabled();
    ImGui::BeginDisabled(busy || (!adapter && ports.empty()));
    if (ui::button(adapter ? "Disconnect" : "Connect adapter", !adapter, -1)) { if (adapter) disconnect(); else connectPort(portPath(), false); }
    ImGui::EndDisabled();
    ui::note("A plugged-in adapter is found automatically. The DiskBuddy64 and DumpMaster64 need their switch set to UART.");

    ui::section("Drive");
    ImGui::BeginDisabled(!ready);
    float half = (w - ImGui::GetStyle().ItemSpacing.x) / 2;
    ImGui::BeginGroup();
    if (ui::combo("Device", devIdx, { "8", "9", "10", "11" }, half)) {
      app::store::setNum("device", devIdx);
      int dev = device();
      iec::Adapter* ap = adapter.get();
      task([this, ap, dev]() {
        S st;
        if (!ap->checkDevice(dev, st)) { post([this, dev]() { driveInfo = "No drive answers as device " + std::to_string(dev) + "."; driveStatus.clear(); }); return; }
        int magic = ap->detectDevice(dev);
        auto it = iec::DEVICES.find(magic);
        S model = it != iec::DEVICES.end() ? it->second : "Unknown drive";
        post([this, dev, st, model]() { driveInfo = model + " as drive " + std::to_string(dev); driveStatus = "Status: " + st; });
      });
    }
    ImGui::EndGroup();
    ImGui::SameLine();
    ImGui::BeginGroup();
    ui::label(" ");
    if (ui::button("Find drives", false, half)) {
      iec::Adapter* ap = adapter.get();
      task([this, ap]() {
        actW("Looking for drives\xE2\x80\xA6");
        auto found = findDrivesWith(*ap);
        post([this, found]() { showDrives(found); });
      });
    }
    ImGui::EndGroup();
    ImGui::EndDisabled();
    ImGui::TextWrapped("%s", driveInfo.c_str());
    if (!driveStatus.empty()) ui::note(driveStatus);

    ui::section("Read disk");
    ImGui::BeginDisabled(busy);
    ui::segmented("rt", readTracks, { "35 tracks", "40 tracks" }, w);
    ui::check("Only read sectors marked as used", readBam);
    ui::check("Add error info for unreadable sectors", readErrInfo);
    ImGui::EndDisabled();
    ImGui::BeginDisabled(!ready);
    if (ui::button("Read disk", true, -1)) readDisk();
    ImGui::EndDisabled();

    ui::section("Write disk");
    ImGui::BeginDisabled(busy);
    if (ui::button(writeImage.empty() ? "Choose D64 image\xE2\x80\xA6" : "Choose another image\xE2\x80\xA6", false, -1)) writeDialog();
    ImGui::EndDisabled();
    if (!writeName.empty()) { ImGui::PushFont(app::fontBold, 0); ImGui::TextWrapped("%s", writeName.c_str()); ImGui::PopFont(); }
    if (!writeInfo.empty()) ui::rich(writeImage.empty() ? "<bad>" + writeInfo + "</bad>" : writeInfo, w);
    else ui::note("Drop a .d64 file on the window or choose one. 35 and 40 track images can be written.");
    ImGui::BeginDisabled(busy);
    ui::check("Only write sectors marked as used", writeBam);
    ui::check("Verify after writing", writeVerify);
    ImGui::EndDisabled();
    ImGui::BeginDisabled(!ready || writeImage.empty());
    if (ui::button("Write disk\xE2\x80\xA6", false, -1)) writeDisk();
    ImGui::EndDisabled();

    ui::section("Format disk");
    ImGui::BeginDisabled(busy);
    ui::beginFields();
    ui::nextField(2);
    ui::field("Disk name", fmtName, nullptr, -1);
    ui::nextField();
    ui::field("ID", fmtId, nullptr, -1);
    ui::endFields();
    if (fmtName.size() > 16) fmtName.resize(16);
    if (fmtId.size() > 2) fmtId.resize(2);
    ui::segmented("ft", fmtTracks, { "35 tracks", "40 tracks" }, w);
    ui::check("Bump the head first", fmtBump);
    ui::check("Clear the tracks first", fmtClear);
    ui::check("Verify every track", fmtVerify);
    ImGui::EndDisabled();
    ImGui::BeginDisabled(!ready);
    if (ui::button("Format disk\xE2\x80\xA6", false, -1)) formatDisk();
    ImGui::EndDisabled();

    ui::section("Directory");
    ImGui::BeginDisabled(!ready);
    if (ui::button("Read directory", false, -1)) readDirectory();
    ImGui::EndDisabled();

    ui::section("Firmware update");
    fw.draw(busy);
    ui::endSidebar();
  }

  // ---------------------------------------------------------------- view
  void diskMap(float width) {
    const auto& th = app::theme();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    float pd = ui::s(10), gap = ui::s(2), labelH = ImGui::GetTextLineHeight();
    float cell = std::floor(std::clamp((width - 2 * pd - gap * (mapTracks - 1)) / mapTracks, ui::s(7), ui::s(16)));
    float gw = mapTracks * cell + (mapTracks - 1) * gap, gh = 21 * cell + 20 * gap;
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    float boxW = std::max(width, gw + 2 * pd);
    ImVec2 b(p0.x + boxW, p0.y + labelH + gh + 2 * pd + ui::s(4));
    dl->AddRectFilled(p0, b, IM_COL32(0x1E, 0x1E, 0x1E, 255), ui::s(6));
    ImGui::InvisibleButton("##map", ImVec2(boxW, b.y - p0.y));
    bool hov = ImGui::IsItemHovered();
    ImVec2 m = ImGui::GetIO().MousePos;
    float gx = p0.x + (boxW - gw) * 0.5f, gy = p0.y + pd + labelH + ui::s(4);
    const ImU32 COL[6] = { IM_COL32(0x3A, 0x3A, 0x3A, 255), IM_COL32(0x2A, 0x2A, 0x2A, 255), IM_COL32(0xED, 0xF1, 0x71, 255),
                           IM_COL32(0x56, 0xAC, 0x4D, 255), IM_COL32(0xD9, 0x4F, 0x55, 255), IM_COL32(0x75, 0xCE, 0xC8, 255) };
    const char* WHAT[6] = { "not transferred yet", "skipped (free in the BAM)", "in progress", "done", "error", "verified" };
    ImGui::PushFont(nullptr, 11.0f);
    S tip;
    for (int t = 1; t <= mapTracks; t++) {
      float cx = gx + (t - 1) * (cell + gap);
      if (t == 1 || t % 5 == 0) {
        S l = std::to_string(t);
        dl->AddText(ImVec2(cx + (cell - ImGui::CalcTextSize(l.c_str()).x) * 0.5f, p0.y + pd), IM_COL32(0x8A, 0x8A, 0x8A, 255), l.c_str());
      }
      for (int s = 0; s < spt(t); s++) {
        ImVec2 a(cx, gy + s * (cell + gap)), c(a.x + cell, a.y + cell);
        uint8_t st = cells[t][s];
        if (st == SKIP) dl->AddRect(a, c, IM_COL32(0x4A, 0x4A, 0x4A, 255), ui::s(1));
        else dl->AddRectFilled(a, c, COL[st], ui::s(1));
        if (hov && m.x >= a.x && m.x < c.x + gap && m.y >= a.y && m.y < c.y + gap)
          tip = "Track " + std::to_string(t) + ", sector " + std::to_string(s) + ": " + WHAT[st];
      }
    }
    ImGui::PopFont();
    if (!tip.empty()) ImGui::SetTooltip("%s", tip.c_str());
    ImGui::Spacing();
    float sw = ImGui::GetTextLineHeight() * 0.75f;
    const int order[6] = { 0, 1, 2, 3, 5, 4 };
    const char* names[6] = { "Waiting", "Skipped", "In progress", "Done", "Verified", "Error" };
    for (int k = 0; k < 6; k++) {
      if (k) ImGui::SameLine(0, ui::s(14));
      ImVec2 p = ImGui::GetCursorScreenPos();
      ImVec2 a(p.x, p.y + (ImGui::GetTextLineHeight() - sw) * 0.5f), c(a.x + sw, a.y + sw);
      if (order[k] == SKIP) dl->AddRect(a, c, IM_COL32(0x6A, 0x6A, 0x6A, 255), 1); else dl->AddRectFilled(a, c, COL[order[k]], 1);
      ImGui::Dummy(ImVec2(sw + ui::s(4), sw));
      ImGui::SameLine(0, 0);
      ImGui::TextDisabled("%s", names[k]);
    }
    (void)th;
  }

  void listing(const Listing& l, float width) {
    const auto& f = petscii::font();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    float cs = std::max(6.0f, std::min(std::floor(ui::s(16) / 8) * 8, std::floor((width - ui::s(28)) / 28)));
    float lh = cs + ui::s(3), pd = ui::s(10), border = ui::s(8);
    int lines = (int)l.entries.size() + 2;
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    float w = 28 * cs + 2 * pd + 2 * border, h = lines * lh + 2 * pd + 2 * border;
    dl->AddRectFilled(p0, ImVec2(p0.x + w, p0.y + h), C64_LIGHT, ui::s(4));
    dl->AddRectFilled(ImVec2(p0.x + border, p0.y + border), ImVec2(p0.x + w - border, p0.y + h - border), C64_BLUE);
    float x = p0.x + border + pd, y = p0.y + border + pd;
    std::vector<int> head = { 0x22 };
    for (uint8_t b : l.name) head.push_back(b);
    head.push_back(0x22); head.push_back(0x20);
    for (uint8_t b : l.id) head.push_back(b);
    head.push_back(0x20);
    for (uint8_t b : l.dos) head.push_back(b);
    float hx = x + f.text(dl, ImVec2(x, y), petscii::fromAscii("0 "), cs, C64_LIGHT);
    f.text(dl, ImVec2(hx, y), head, cs, C64_LIGHT, 0, true);
    y += lh;
    for (auto& e : l.entries) {
      std::vector<int> line = petscii::fromAscii(std::to_string(e.blocks));
      while (line.size() < 5) line.push_back(0x20);
      std::vector<int> q = { 0x22 };
      size_t k = 0;
      for (; k < e.name.size() && e.name[k] != 0xA0; k++) q.push_back(e.name[k]);
      q.push_back(0x22);
      for (k = k + 1; k < e.name.size(); k++) q.push_back(e.name[k] == 0xA0 ? 0x20 : e.name[k]);
      while (q.size() < 18) q.push_back(0x20);
      line.insert(line.end(), q.begin(), q.end());
      line.push_back(e.type & 0x80 ? 0x20 : 0x2A);
      auto t = petscii::fromAscii((e.type & 7) < 5 ? d64e::TYPES[e.type & 7] : "???");
      line.insert(line.end(), t.begin(), t.end());
      if (e.type & 0x40) line.push_back(0x3C);
      f.text(dl, ImVec2(x, y), line, cs, C64_LIGHT);
      y += lh;
    }
    f.text(dl, ImVec2(x, y), petscii::fromAscii(std::to_string(l.blocksFree) + " BLOCKS FREE."), cs, C64_LIGHT);
    ImGui::Dummy(ImVec2(w, h));
  }

  void testArgs() {
    if (argDone) return;
    argDone = true;
    if (!argWrite.empty()) chooseWriteFile(argWrite);
    if (argDemo) {
      // shows the screens of a finished read without hardware (screenshots for the documentation)
      Bytes b;
      if (app::readFile(argWrite, b)) showResult(b);
      dir = result;
      buildMap(35);
      for (int t = 1; t <= 35; t++) for (int s = 0; s < spt(t); s++) cells[t][s] = t < 30 ? ((t * 7 + s) % 23 == 0 ? ERR : OK) : t == 30 ? (s < 9 ? OK : s == 9 ? BUSY : IDLE) : IDLE;
      for (int s = 0; s < spt(18); s++) if (s > 3) cells[18][s] = SKIP;
      busy = true;
      activity = "Reading: track 30 of 35";
      stats = "598 of 683 sectors, 6 errors, 21 s";
      log("Found DumpMaster64, firmware 1.3.");
      log("Drive 8: CBM 1541-II.");
      log("Reading 35 tracks from drive 8.");
    }
  }
  void frame() override {
    ImGuiIO& io = ImGui::GetIO();
    testArgs();
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_O, false) && !busy) writeDialog();
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) saveImage();
    sidebar();
    ui::beginView();
    ui::beginToolbar();
    if (busy && !fw.running()) {
      ImGui::BeginDisabled(cancel);
      if (ui::button("Stop after this track")) { cancel = true; act("Stopping after this track\xE2\x80\xA6"); }
      ImGui::EndDisabled();
      ImGui::SameLine();
      ui::spinner(ui::s(8));
      ImGui::SameLine();
    }
    ImGui::AlignTextToFramePadding();
    if (activityErr) ImGui::PushStyleColor(ImGuiCol_Text, app::col4(app::theme().bad));
    ImGui::TextUnformatted(activity.c_str());
    if (activityErr) ImGui::PopStyleColor();
    if (!stats.empty()) ui::toolbarHint(stats.c_str());
    ui::endToolbar();

    ImVec2 avail = ImGui::GetContentRegionAvail();
    ImGui::BeginChild("##body", avail);
    float pad = ui::s(16);
    ImGui::SetCursorPos(ImVec2(pad, pad * 0.75f));
    float w = avail.x - 2 * pad - ImGui::GetStyle().ScrollbarSize;
    ImGui::BeginGroup();
    ui::subheading("Disk");
    diskMap(std::min(w, ui::s(860)));
    ImGui::Dummy(ImVec2(0, ui::s(10)));
    // results: image read, directory, log
    float colW = std::min(ui::s(500), (w - 2 * pad) / 3);
    float listW = 28 * std::max(6.0f, std::min(std::floor(ui::s(16) / 8) * 8, std::floor((colW - ui::s(28)) / 28))) + ui::s(36);
    ImGui::BeginGroup();
    ui::subheading("Image read from the disk");
    if (image.empty()) ui::note("After Read disk, the directory of the image appears here.");
    else {
      if (result.valid) listing(result, colW); else ui::rich("<warn>The image has no valid directory.</warn>", listW);
      ImGui::Spacing();
      ImGui::TextUnformatted(imageName.c_str());
      ImGui::SameLine();
      ImGui::TextDisabled("(%s bytes)", thousands((long long)image.size()).c_str());
      if (ui::button("Save D64\xE2\x80\xA6", true)) saveImage();
    }
    ImGui::Dummy(ImVec2(listW, 0));
    ImGui::EndGroup();
    ImGui::SameLine(0, pad);
    ImGui::BeginGroup();
    ui::subheading("Directory of the disk");
    if (!dir.valid) ui::note("Read directory shows the directory of the disk in the drive.");
    else listing(dir, colW);
    ImGui::Dummy(ImVec2(listW, 0));
    ImGui::EndGroup();
    ImGui::SameLine(0, pad);
    ImGui::BeginGroup();
    ui::subheading("Log");
    float logW = std::max(ui::s(220), w - ImGui::GetCursorPosX() + pad);
    const auto& th = app::theme();
    ImGui::PushStyleColor(ImGuiCol_ChildBg, app::col4(th.surface));
    ImGui::BeginChild("##log", ImVec2(logW, std::max(ui::s(200), ImGui::GetContentRegionAvail().y - pad)), ImGuiChildFlags_Borders);
    for (auto& l : logLines) {
      ImGui::TextDisabled("%s", l.time.c_str());
      ImGui::SameLine();
      if (l.err) ImGui::PushStyleColor(ImGuiCol_Text, app::col4(th.bad));
      ImGui::PushTextWrapPos(0);
      ImGui::TextUnformatted(l.text.c_str());
      ImGui::PopTextWrapPos();
      if (l.err) ImGui::PopStyleColor();
    }
    if (logLines.empty()) ImGui::TextDisabled("Messages about the adapter, the drive and the transfers appear here.");
    if (logScroll) { ImGui::SetScrollHereY(1.0f); logScroll = false; }
    ImGui::EndChild();
    ImGui::PopStyleColor();
    ImGui::EndGroup();
    ImGui::EndGroup();
    ImGui::Dummy(ImVec2(0, pad));
    ImGui::EndChild();
    ui::endView();
  }
  void status() override {
    S s = adapter ? adapter->kind + " on " + adapter->port.path() + "  \xC2\xB7  drive " + std::to_string(device()) : S("No adapter connected");
    ImGui::TextUnformatted(s.c_str());
  }
  void help() override {
    ui::rich("<b>C64 Disk Transfer</b> reads a floppy disk in a 1541 into a D64 image, writes D64 images to disks, formats disks and shows "
             "directories. It works with the DiskBuddy64, the DiskMaster64 and the DumpMaster64 of the C64 Collection; the drive gets a fast "
             "loader uploaded into its memory before every transfer.<br><br>"
             "<b>Connecting:</b> plug in the adapter (DiskBuddy64 and DumpMaster64 with the switch on UART) and connect the drive. "
             "The adapter is found automatically; otherwise choose its port and click Connect adapter. On Linux your user needs to be in the "
             "group \"dialout\" (or \"uucp\").<br><br>"
             "<b>Reading:</b> unreadable sectors are filled like a freshly formatted disk and, if chosen, marked in the error info at the end of "
             "the image. <b>Only read sectors marked as used</b> is faster but misses data that copy protections hide in free sectors.<br><br>"
             "<b>Writing</b> overwrites the disk in the drive; it can verify every sector afterwards. <b>Formatting</b> creates an empty disk "
             "with 35 or 40 tracks.<br><br>"
             "The disk map shows every sector of the transfer. <b>Stop after this track</b> ends a transfer early.<br><br>"
             "<b>Firmware update:</b> DiskBuddy64 and DumpMaster64 are flashed over UPDI (mode switch on UPDI); the DiskMaster64 restarts in "
             "its USB bootloader by itself (or hold BOOT while plugging it in).");
  }
};

}  // namespace

int main(int argc, char** argv) {
  static app::Config cfg;
  cfg.id = "d64-transfer"; cfg.exe = "d64transfer"; cfg.title = "C64 Disk Transfer"; cfg.bin = "D64Transfer"; cfg.version = PT_VERSION;
  cfg.suite = "C64-Tools";
  cfg.about = "Reads floppy disks in a 1541 into D64 images, writes D64 images to disks and formats disks with the DiskBuddy64, DiskMaster64 or DumpMaster64.";
  cfg.w = 1400; cfg.h = 900;
  static Transfer tool;
  return app::run(cfg, tool, argc, argv);
}
