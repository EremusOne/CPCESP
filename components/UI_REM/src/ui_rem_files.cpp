/*

UI_REM, the interface shared by the RETROESPMachine emulators, from ESPectrum's OSD

Copyright (c) 2023-2026 Víctor Iborra [Eremus] and 2023 David Crespo [dcrespo3d]
https://github.com/EremusOne/ESPectrum

Based on ZX-ESPectrum-Wiimote
Copyright (c) 2020-2022 David Crespo [dcrespo3d]
https://github.com/dcrespo3d/ZX-ESPectrum-Wiimote

Based on previous work by Ramón Martinez and Jorge Fuertes
https://github.com/rampa069/ZX-ESPectrum

Inspired by Pete Todd's Awful Spectrum Emulator
https://github.com/retrogubbins/paseVGA

This program is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program.  If not, see <https://www.gnu.org/licenses/>.

*/

// Directory indexing for the file dialog, from ESPectrum's FileUtils.cpp
//
// Each folder gets a hidden index file per file type: one fixed FD_RECLEN
// record per entry (folders first, prefixed with a space, then files, both
// sorted), followed by a 20 digit hash of the names. The dialog reads rows
// straight from it, so a folder of thousands of files costs no memory, and
// only rebuilds it when the hash or the entry count no longer match.

#include "ui_rem.h"
#include "ui_rem_texts.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/unistd.h>
#include "esp_heap_caps.h"
#include "ff.h"

#pragma GCC optimize("O2")

#define DIR_STATS_CACHE_DEPTH 4
// Folders with fewer entries than this are cheap enough to rescan every time,
// so they're not worth taking one of the cache slots away from bigger folders.
#define DIR_STATS_CACHE_MIN_ITEMS 1024
// Fixed-size path buffer (instead of std::string) so the whole cache is one
// plain-data block that can be allocated straight into PSRAM.
#define DIR_STATS_CACHE_PATH_LEN 256

// Names read, sorted and held in memory per merge pass, without PSRAM
#define DIR_CACHE_SIZE 256
#define DIR_CACHE_SIZE_NOPSRAM 128

ui_ftype_t* UI_REM::fileTypes = nullptr;
uint8_t UI_REM::numFileTypes = 0;
string UI_REM::MountPoint = "/sd";
string UI_REM::TmpDir = "/.tmp";

void (*UI_REM::cfg_fileDialogOrigin)(uint16_t& x, uint16_t& y) = nullptr;
bool (*UI_REM::cfg_storageReady)() = nullptr;
void (*UI_REM::cfg_storageError)() = nullptr;
string (*UI_REM::cfg_fileNew)(uint8_t ftype, const string& fdir) = nullptr;
void (*UI_REM::cfg_fileDelete)(uint8_t ftype, const string& path) = nullptr;
void (*UI_REM::cfg_fileRename)(uint8_t ftype, const string& path) = nullptr;
bool (*UI_REM::cfg_zipList)(const string& zipPath, vector<string>& names) = nullptr;
bool (*UI_REM::cfg_zipExtract)(const string& zipPath, const string& entry, const string& destPath) = nullptr;
bool (*UI_REM::cfg_zipEntryInfo)(const string& zipPath, const string& entry, long& size, long& csize) = nullptr;
void (*UI_REM::cfg_fileInfo)(uint8_t ftype, const string& path, vector<string>& lines) = nullptr;
const ui_icon_t* (*UI_REM::cfg_fileIcon)(uint8_t ftype, const string& name) = nullptr;
string (*UI_REM::cfg_fatfsPath)(const string& vfsPath) = nullptr;
bool UI_REM::fdCardFixed = false;

static inline bool hasPsram() { return heap_caps_get_total_size(MALLOC_CAP_SPIRAM) > 0; }

// Allocator that favours PSRAM (when present) for the temporary buffers used
// while (re)indexing directories, so it doesn't compete with internal RAM.
template <class T>
struct psram_allocator {
    typedef T value_type;
    psram_allocator() noexcept {}
    template <class U> psram_allocator(const psram_allocator<U>&) noexcept {}
    T* allocate(size_t n) {
        if (n > std::size_t(-1) / sizeof(T)) return nullptr;
        void *p = hasPsram() ? heap_caps_malloc(n * sizeof(T), MALLOC_CAP_SPIRAM) : malloc(n * sizeof(T));
        return static_cast<T*>(p);
    }
    void deallocate(T* p, size_t) noexcept { free(p); }
};

// Picks how many directory entries can be read, sorted and held in memory in a
// single pass. DirToFile merges each in-memory sorted chunk against the index
// built so far, so the number of merge passes is ceil(item_count / bufferSize):
// sizing this dynamically from available PSRAM (instead of a small fixed
// constant) lets folders with thousands of files be indexed in one or very few
// passes instead of many, which is what makes reindexing slow on big folders.
static int computeDirCacheSize(unsigned int item_count) {
    // DirToFile still needs one slot to create an empty index file.
    if (item_count == 0) return 1;

    if (hasPsram()) {
        const size_t PSRAM_SAFETY   = 512 * 1024;         // headroom left for the rest of the system
        const size_t BYTES_PER_SLOT = FD_RECLEN + 24;     // buffered record + allocator overhead (worst case)
        const int MAX_SLOTS         = 20000;              // sane upper bound regardless of free PSRAM

        multi_heap_info_t psram_info;
        heap_caps_get_info(&psram_info, MALLOC_CAP_SPIRAM);
        size_t available = psram_info.largest_free_block;

        int max_by_psram = (available > PSRAM_SAFETY) ? (int)((available - PSRAM_SAFETY) / BYTES_PER_SLOT) : DIR_CACHE_SIZE;
        int max_slots = (max_by_psram < MAX_SLOTS) ? max_by_psram : MAX_SLOTS;
        if (max_slots < DIR_CACHE_SIZE) max_slots = DIR_CACHE_SIZE;

        return ((int)item_count < max_slots) ? (int)item_count : max_slots;
    } else {
        return ((int)item_count < DIR_CACHE_SIZE_NOPSRAM) ? (int)item_count : DIR_CACHE_SIZE_NOPSRAM;
    }
}

struct DirStatsCacheEntry {
    char path[DIR_STATS_CACHE_PATH_LEN];
    unsigned long hash;
    unsigned int elements;
    unsigned int ndirs;
    bool valid;
};

// Most-recently-used cache of the last DIR_STATS_CACHE_DEPTH directories per
// file type, lazily allocated as one plain-data block in PSRAM (falling back to
// internal RAM if PSRAM isn't available or allocation fails).
static DirStatsCacheEntry (*dirStatsCache)[DIR_STATS_CACHE_DEPTH] = nullptr;

static DirStatsCacheEntry (*ensureDirStatsCache())[DIR_STATS_CACHE_DEPTH] {
    if (!dirStatsCache && UI_REM::numFileTypes) {
        const size_t count = (size_t)UI_REM::numFileTypes * DIR_STATS_CACHE_DEPTH;
        psram_allocator<DirStatsCacheEntry> alloc;
        DirStatsCacheEntry* block = alloc.allocate(count);
        if (!block) block = (DirStatsCacheEntry*) malloc(count * sizeof(DirStatsCacheEntry));
        if (block) {
            memset(block, 0, count * sizeof(DirStatsCacheEntry)); // valid=false, path[0]='\0'
            dirStatsCache = reinterpret_cast<DirStatsCacheEntry (*)[DIR_STATS_CACHE_DEPTH]>(block);
        }
    }
    return dirStatsCache;
}

static string toLower(const std::string& str) {
    std::string lowerStr = str;
    std::transform(lowerStr.begin(), lowerStr.end(), lowerStr.begin(), ::tolower);
    return lowerStr;
}

// Extension in lowercase
string UI_REM::getLCaseExt(const string& filename) {
    // Restrict the search to the last path component: filename can be a full
    // path (e.g. a .zip entry's internal path, shown as-is in the browser), and
    // a dot in an earlier directory segment must not be mistaken for the extension.
    size_t slashPos = filename.find_last_of('/');
    size_t dotPos = filename.rfind('.');
    if (dotPos == string::npos || (slashPos != string::npos && dotPos < slashPos)) return "";
    return toLower(filename.substr(dotPos + 1));
}

void UI_REM::invalidateDirCache(uint8_t ftype) {
    auto cache = ensureDirStatsCache();
    if (cache && ftype < numFileTypes) {
        for (int i = 0; i < DIR_STATS_CACHE_DEPTH; ++i) cache[ftype][i].valid = false;
    }
}

void UI_REM::invalidateDirCache(uint8_t ftype, const string& path) {
    auto cache = ensureDirStatsCache();
    if (cache && ftype < numFileTypes) {
        for (int i = 0; i < DIR_STATS_CACHE_DEPTH; ++i) {
            if (cache[ftype][i].valid && strcmp(cache[ftype][i].path, path.c_str()) == 0)
                cache[ftype][i].valid = false;
        }
    }
}

void UI_REM::clearDirCache() {
    for (uint8_t ftype = 0; ftype < numFileTypes; ++ftype) invalidateDirCache(ftype);
}

int UI_REM::getDirStats(const string& filedir, const vector<string>& filexts, uint8_t ftype, unsigned long* hash, unsigned int* elements, unsigned int* ndirs) {

    auto cache = ensureDirStatsCache();
    if (cache && ftype < numFileTypes) {
        for (int i = 0; i < DIR_STATS_CACHE_DEPTH; ++i) {
            if (cache[ftype][i].valid && strcmp(cache[ftype][i].path, filedir.c_str()) == 0) {
                // Copy by value first: slot i is about to be overwritten by the shift below,
                // and a reference to it would otherwise get clobbered before being reused.
                DirStatsCacheEntry hit = cache[ftype][i];
                *hash = hit.hash;
                *elements = hit.elements;
                *ndirs = hit.ndirs;
                // Move to front: most recently used slot
                for (int j = i; j > 0; --j) cache[ftype][j] = cache[ftype][j - 1];
                cache[ftype][0] = hit;
                return 0;
            }
        }
    }

    *hash = 0; // Name checksum
    unsigned long high;
    DIR* dir;
    struct dirent* de;

    *elements = 0;
    *ndirs = 0;
    unsigned int total_items = 0;

    string fdir = filedir.substr(0, filedir.length() - 1);
    if ((dir = opendir(fdir.c_str())) != nullptr) {
        while ((de = readdir(dir)) != nullptr) {
            if (de->d_type == DT_REG || de->d_type == DT_DIR) {
                if (de->d_name[0] != '.') {
                    bool include_file = false;
                    if (de->d_type == DT_DIR) {
                        include_file = true;
                    } else if (de->d_type == DT_REG) {
                        // Match extension in-place, avoiding a string allocation per entry
                        const char* dot = strrchr(de->d_name, '.');
                        if (dot && dot != de->d_name) {
                            for (size_t i = 0; i < filexts.size(); ++i) {
                                if (strcasecmp(dot + 1, filexts[i].c_str()) == 0) {
                                    include_file = true;
                                    break;
                                }
                            }
                        }
                    }

                    if (include_file) {
                        // Name checksum
                        size_t len = strlen(de->d_name);
                        for (size_t i = 0; i < len; i++) {
                            *hash = (*hash << 4) + de->d_name[i];
                            if ((high = *hash & 0xF0000000)) *hash ^= high >> 24;
                            *hash &= ~high;
                        }
                        if (de->d_type == DT_REG)
                            (*elements)++;
                        else if (de->d_type == DT_DIR)
                            (*ndirs)++;
                    }

                    total_items++;
                    if ((total_items & 0x7F) == 0) vTaskDelay(1);

                }
            }
        }
        closedir(dir);

        if (cache && ftype < numFileTypes && total_items >= DIR_STATS_CACHE_MIN_ITEMS
            && filedir.size() < DIR_STATS_CACHE_PATH_LEN) {
            // Reuse this path's own slot if it's already cached (e.g. invalidated), to
            // avoid keeping a stale duplicate; otherwise evict the least recently used slot.
            int slot = DIR_STATS_CACHE_DEPTH - 1;
            for (int i = 0; i < DIR_STATS_CACHE_DEPTH; ++i) {
                if (strcmp(cache[ftype][i].path, filedir.c_str()) == 0) { slot = i; break; }
            }
            for (int j = slot; j > 0; --j) cache[ftype][j] = cache[ftype][j - 1];

            DirStatsCacheEntry& entry = cache[ftype][0];
            strcpy(entry.path, filedir.c_str());
            entry.hash = *hash;
            entry.elements = *elements;
            entry.ndirs = *ndirs;
            entry.valid = true;
        }

        return 0;
    }

    return -1;
}

bool UI_REM::createDirTree(const string& path) {

    struct stat info;
    size_t pos = path.find('/', 1); // skip the leading slash of the mount point

    while (true) {

        string level = (pos == string::npos) ? path : path.substr(0, pos);

        if (!(stat(level.c_str(), &info) == 0 && (info.st_mode & S_IFDIR))) {
            if (mkdir(level.c_str(), 0755) != 0) {
                printf("Directory creation failed: %s\n", level.c_str());
                return false;
            }
        }

        if (pos == string::npos) break;
        pos = path.find('/', pos + 1);

    }

    return true;

}

string UI_REM::createTmpDir() {
    string tempDir = MountPoint + TmpDir;
    if (!createDirTree(tempDir)) {
        printf("TMP directory creation failed\n");
        return "";
    }
    return tempDir;
}

// Sweeps away everything left in the tmp dir by a previous session: stray
// zip-extraction subfolders and any leftover index/scratch files.
void UI_REM::cleanTmpDir() {

    string tempDir = MountPoint + TmpDir;

    DIR* dir = opendir(tempDir.c_str());
    if (!dir) return; // didn't exist yet: nothing to clean

    struct dirent* de;
    while ((de = readdir(dir)) != NULL) {
        if (de->d_name[0] == '.' && (de->d_name[1] == '\0' || (de->d_name[1] == '.' && de->d_name[2] == '\0'))) continue;
        string full = tempDir + "/" + de->d_name;
        if (de->d_type == DT_DIR) {
            DIR* sub = opendir(full.c_str());
            if (sub) {
                struct dirent* sde;
                while ((sde = readdir(sub)) != NULL) {
                    if (sde->d_type == DT_DIR) continue;
                    remove((full + "/" + sde->d_name).c_str());
                }
                closedir(sub);
            }
            rmdir(full.c_str());
        } else {
            remove(full.c_str());
        }
    }
    closedir(dir);

}

// Comma separated extensions to a list
static vector<string> splitExts(const string& exts) {
    vector<string> v;
    size_t pos = 0;
    string ss = exts;
    while ((pos = ss.find(",")) != string::npos) {
        v.push_back(ss.substr(0, pos));
        ss.erase(0, pos + 1);
    }
    v.push_back(ss);
    return v;
}

// Reads a folder for the indexer: through FatFs when the emulator gives the
// FatFs path, which brings size, date and attributes of each entry at no cost;
// else through the VFS, names only.
struct DirReader {
    bool ff = false;
    FF_DIR fdir;
    FILINFO fno;
    DIR* vdir = nullptr;

    bool open(const string& vfsPath) {
        if (UI_REM::cfg_fatfsPath) {
            string p = UI_REM::cfg_fatfsPath(vfsPath);
            if (!p.empty() && f_opendir(&fdir, p.c_str()) == FR_OK) { ff = true; return true; }
        }
        vdir = opendir(vfsPath.c_str());
        return vdir != nullptr;
    }

    // Next entry, false at the end. meta gets FD_META_LEN characters.
    bool next(const char*& name, bool& isDir, bool& isFile, char* meta) {
        if (ff) {
            if (f_readdir(&fdir, &fno) != FR_OK || !fno.fname[0]) return false;
            name = fno.fname;
            isDir = (fno.fattrib & AM_DIR) != 0;
            isFile = !isDir;
            snprintf(meta, FD_META_LEN + 1, "%08lX%04X%04X%c", (unsigned long) fno.fsize,
                     (unsigned) fno.fdate, (unsigned) fno.ftime, (fno.fattrib & AM_RDO) ? 'R' : '-');
            return true;
        }
        struct dirent* de = readdir(vdir);
        if (!de) return false;
        name = de->d_name;
        isDir = de->d_type == DT_DIR;
        isFile = de->d_type == DT_REG;
        memset(meta, ' ', FD_META_LEN);
        meta[FD_META_LEN] = '\0';
        return true;
    }

    void close() {
        if (ff) f_closedir(&fdir); else if (vdir) closedir(vdir);
        ff = false;
        vdir = nullptr;
    }
};

// Index record without its newline: the name padded to FD_NAME_LEN, a space
// and the metadata. The padding sorts before any character a name can have,
// so records sort as their names do.
static void makeRecord(char* rec, const char* name, const char* meta) {
    size_t len = strlen(name);
    if (len > FD_NAME_LEN) len = FD_NAME_LEN;
    memcpy(rec, name, len);
    memset(rec + len, ' ', FD_NAME_LEN + 1 - len);
    memcpy(rec + FD_NAME_LEN + 1, meta, FD_META_LEN);
    rec[FD_RECLEN - 1] = '\0';
}

// One fixed FD_RECLEN record: a record from makeRecord (or a bare name, no
// metadata) padded with spaces, newline at the end
static void writeIndexRecord(FILE* fout, const char* rec) {
    char out_buf[FD_RECLEN];
    size_t len = strlen(rec);
    if (len > FD_RECLEN - 1) len = FD_RECLEN - 1;
    memset(out_buf, ' ', FD_RECLEN - 1);
    memcpy(out_buf, rec, len);
    out_buf[FD_RECLEN - 1] = '\n';
    fwrite(out_buf, sizeof(char), FD_RECLEN, fout);
}

void UI_REM::DirToFile(string fpath, uint8_t ftype, unsigned long hash, unsigned int item_count) {

    FILE* fin = nullptr;
    FILE* fout = nullptr;
    // Fixed buffers instead of std::string: records are FD_RECLEN chars,
    // well beyond small-string-optimization, so every std::string copy/concat here
    // would be a hidden per-item heap allocation.
    char fname1[FD_RECLEN] = "";
    char fname2[FD_RECLEN] = "";
    char fnameLastSaved[FD_RECLEN] = "";

    const uint8_t lang = uiLang(curLang());

    std::vector<std::string> filexts = splitExts(fileTypes[ftype].fileExts);

    // Remove previous dir file
    remove((fpath + fileTypes[ftype].indexFilename).c_str());

    string fdir = fpath.substr(0, fpath.length() - 1);
    DirReader dir;
    if (!dir.open(fdir)) {
        printf("Error opening %s\n", fpath.c_str());
        return;
    }

    progressDialog(FD_INDEXING[lang], FD_INDEXING_SORT[lang], 0, 0);

    int items_processed = 0;
    bool more = true; // Entries left in the folder
    char meta[FD_META_LEN + 1];
    memset(meta, ' ', FD_META_LEN);
    meta[FD_META_LEN] = '\0';

    elements = 0;
    ndirs = 0;

    bool readFile1 = false, readFile2 = true;
    bool eof1 = true, eof2 = false;
    bool holdFile2 = false;

    int n = 1;

    if (fpath != ( MountPoint + "/" ) ) {
        makeRecord(fname1, "  ..", meta);
        eof1 = false;
    }

    string tempDir = createTmpDir();
    if ( tempDir == "" ) {
        dir.close();
        progressDialog("","",0,2);
        return;
    }

    struct DirEntry { char name[FD_RECLEN]; };

    int bufferSize = computeDirCacheSize(item_count); // Size of buffer to read and sort

    // Single bulk allocation for names + a parallel index array to sort: avoids
    // one malloc/free per directory entry, which was the actual bottleneck.
    psram_allocator<DirEntry> entryAlloc;
    psram_allocator<int> orderAlloc;
    DirEntry* entries = entryAlloc.allocate(bufferSize);
    int* order = orderAlloc.allocate(bufferSize);
    while ( (!entries || !order) && bufferSize > DIR_CACHE_SIZE ) {
        if ( entries ) { entryAlloc.deallocate(entries, bufferSize); entries = nullptr; }
        if ( order )   { orderAlloc.deallocate(order, bufferSize); order = nullptr; }
        bufferSize = (bufferSize / 2 < DIR_CACHE_SIZE) ? DIR_CACHE_SIZE : bufferSize / 2;
        entries = entryAlloc.allocate(bufferSize);
        order = orderAlloc.allocate(bufferSize);
    }
    if ( !entries || !order ) {
        if ( entries ) entryAlloc.deallocate(entries, bufferSize);
        if ( order )   orderAlloc.deallocate(order, bufferSize);
        dir.close();
        progressDialog("","",0,2);
        return;
    }
    int entryCount = 0;
    int entryPos = 0;

    const string tmpIndex = tempDir + "/" + fileTypes[ftype].indexFilename + ".tmp.";

    while ( !eof2 || ( fin && !feof(fin)) ) {

        fnameLastSaved[0] = '\0';

        holdFile2 = false;

        fout = fopen((tmpIndex + std::to_string(n&1)).c_str(), "wb");
        if ( !fout ) {
            if ( fin ) fclose( fin );
            dir.close();
            entryAlloc.deallocate(entries, bufferSize);
            orderAlloc.deallocate(order, bufferSize);
            progressDialog("","",0,2);
            return;
        }

        setvbuf(fout, NULL, _IOFBF, 1024);

        while (1) {

            if ( readFile1 ) {
                if ( !fin || feof( fin ) ) eof1 = true;
                if ( !eof1 ) {
                    size_t res = fread( fname1, sizeof(char), FD_RECLEN, fin);
                    if ( !res || feof( fin ) ) {
                        eof1 = true;
                    } else {
                        fname1[FD_RECLEN-1] = '\0';
                    }
                }
                readFile1 = false;
            }

            if ( readFile2 ) {

                if (entryPos >= entryCount) { // Buffer exhausted: refill with directory entries

                    int scanned_entries = 0;
                    entryCount = 0;
                    const char* dname;
                    bool isDir, isFile;
                    while ( entryCount < bufferSize && (more = dir.next(dname, isDir, isFile, meta)) ) {
                        scanned_entries++;
                        if ((scanned_entries & 0x7F) == 0) vTaskDelay(1);
                        if (dname[0] != '.') {
                            char* name = entries[entryCount].name;
                            bool matched = false;
                            if (isDir) {
                                // Directory names are prefixed with a space so they sort before files
                                char tmp[FILENAMELEN + 1];
                                tmp[0] = ' ';
                                strncpy(tmp + 1, dname, FILENAMELEN - 1);
                                tmp[FILENAMELEN] = '\0';
                                makeRecord(name, tmp, meta);
                                ndirs++;
                                matched = true;
                            } else if (isFile) {
                                // Match extension in-place, avoiding a string allocation per entry
                                const char* dot = strrchr(dname, '.');
                                if (dot && dot != dname) {
                                    for (size_t i = 0; i < filexts.size(); ++i) {
                                        if (strcasecmp(dot + 1, filexts[i].c_str()) == 0) {
                                            makeRecord(name, dname, meta);
                                            elements++;
                                            matched = true;
                                            break;
                                        }
                                    }
                                }
                            }
                            if (matched) {
                                order[entryCount] = entryCount;
                                entryCount++;
                            }
                        }
                    }

                    entryPos = 0;

                    // Sort an index array instead of the (fixed-size) entries themselves
                    std::sort(order, order + entryCount, [entries](int a, int b) {
                        return strcasecmp(entries[a].name, entries[b].name) < 0;
                    });

                }

                if (entryPos < entryCount) {

                    strcpy(fname2, entries[order[entryPos]].name);
                    entryPos++;

                    items_processed++;

                    // Throttle progress dialog redraws: updating on every single
                    // item is a major cost on big folders
                    if ( (items_processed & 0x3f) == 0 || items_processed == (int)item_count ) {
                        progressDialog("","",(float) 100 / ((float) item_count / (float) items_processed),1);
                        vTaskDelay(1);
                    }

                } else {
                    if ( !more ) eof2 = true;
                }

                readFile2 = false;
                holdFile2 = false;
            }

            const char* fnameToSave = nullptr;

            if ( eof1 ) {
                if ( eof2 || holdFile2 || strcasecmp(fnameLastSaved, fname2) > 0 ) {
                    break;
                }
                fnameToSave = fname2;
                readFile2 = true;
            } else
            // eof2 || fname1 < fname2: fname2 comes sorted, nothing smaller can follow in this chunk
            if ( eof2 || strcasecmp(fname1, fname2) < 0 ) {
                fnameToSave = fname1;
                readFile1 = true;
            } else
            if ( strcasecmp(fname1, fname2) > 0 && strcasecmp(fnameLastSaved, fname2) > 0 ) {
                // fname1 > fname2 && last > fname2
                holdFile2 = true;
                fnameToSave = fname1;
                readFile1 = true;
            } else {
                if ( strcasecmp(fnameLastSaved, fname2) > 0 ) {
                    break;
                }
                fnameToSave = fname2;
                readFile2 = true;
            }

            if ( fnameToSave ) {
                writeIndexRecord(fout, fnameToSave);
                strcpy(fnameLastSaved, fnameToSave);
            }
        }

        if ( fin ) {
            fclose(fin);
            fin = nullptr;
        }

        fclose(fout);

        if ( eof1 && eof2 ) break;

        fin = fopen((tmpIndex + std::to_string(n&1)).c_str(), "rb");
        if ( !fin ) {
            entryAlloc.deallocate(entries, bufferSize);
            orderAlloc.deallocate(order, bufferSize);
            dir.close();
            progressDialog("","",0,2);
            return;
        }

        setvbuf(fin, NULL, _IOFBF, 512);

        eof1 = false;
        readFile1 = true;

        n++;
    }

    entryAlloc.deallocate(entries, bufferSize);
    orderAlloc.deallocate(order, bufferSize);

    if ( fin ) fclose(fin);
    dir.close();

    rename((tmpIndex + std::to_string(n&1)).c_str(), (fpath + fileTypes[ftype].indexFilename).c_str());

    // Directory hash goes after the last record
    fout = fopen((fpath + fileTypes[ftype].indexFilename).c_str(), "a");
    if ( !fout ) {
        progressDialog("","",0,2);
        return;
    }

    fprintf( fout, "%020lu", hash );
    fclose(fout);

    if ( n ) {
        progressDialog(FD_INDEXING[lang], FD_INDEXING_CLEAN[lang], 0, 1);
        remove((tmpIndex + std::to_string((n-1)&1)).c_str());
        progressDialog("","",(float) 100, 1);
    }

    progressDialog("","",0,2);

}

bool UI_REM::isZipPath(const string& fdir, string* zipRealPath) {
    if (!cfg_zipList) return false;
    if (fdir.length() < 2) return false; // "/" alone: can't be a zip
    string noslash = fdir.substr(0, fdir.length() - 1); // strip trailing '/'
    size_t lastSlash = noslash.find_last_of('/');
    string lastSeg = (lastSlash == string::npos) ? noslash : noslash.substr(lastSlash + 1);
    if (getLCaseExt(lastSeg) != "zip") return false;
    if (zipRealPath) *zipRealPath = MountPoint + noslash;
    return true;
}

// Index of a .zip: the same record format as DirToFile, listing, flat, every
// entry whose extension matches, with its full internal path as the name
bool UI_REM::zipToIndex(const string& zipPath, const vector<string>& filexts, const string& outIndexPath, unsigned int* elements) {

    if (!cfg_zipList) return false;

    std::vector<std::string> names;
    if (!cfg_zipList(zipPath, names)) return false;

    std::vector<std::string> matched;
    for (const string& name : names) {
        if (name.length() >= FILENAMELEN) continue; // won't roundtrip through the index, skip
        string ext = getLCaseExt(name);
        for (size_t e = 0; e < filexts.size(); e++) {
            if (ext == filexts[e]) { matched.push_back(name); break; }
        }
    }
    std::vector<std::string>().swap(names);

    std::sort(matched.begin(), matched.end(), [](const string& a, const string& b) {
        return strcasecmp(a.c_str(), b.c_str()) < 0;
    });

    FILE* fout = fopen(outIndexPath.c_str(), "wb");
    if (!fout) return false;

    // Always a way back out: we're always "inside" something when browsing a zip
    writeIndexRecord(fout, "  ..");
    // Names fill the name field; the metadata stays blank (spaces)

    for (size_t i = 0; i < matched.size(); i++) writeIndexRecord(fout, matched[i].c_str());

    fclose(fout);

    if (elements) *elements = (unsigned int) matched.size();

    return true;
}

// Monotonically increasing counter so that extracting two zip entries that
// share a base name never collide: each extraction gets its own numbered
// subfolder under the tmp dir, so the earlier one is never overwritten while it
// may still be in use (a playing tape, an open disk...).
static uint32_t zipExtractCounter = 0;

bool UI_REM::extractZipEntryToTmp(const string& zipPath, const string& entryName, string& outFileName, string& outDir) {

    if (!cfg_zipExtract) return false;

    string tempDir = createTmpDir();
    if (tempDir == "") return false;

    string extractDir = tempDir + "/z" + std::to_string(zipExtractCounter++);
    if (mkdir(extractDir.c_str(), 0755) != 0) {
        printf("ZIP extract dir creation failed\n");
        return false;
    }

    // Flatten to just the base name inside its own extraction dir
    string baseName = entryName;
    size_t lastSlash = baseName.find_last_of('/');
    if (lastSlash != string::npos) baseName = baseName.substr(lastSlash + 1);

    if (!cfg_zipExtract(zipPath, entryName, extractDir + "/" + baseName)) {
        rmdir(extractDir.c_str());
        return false;
    }

    outFileName = baseName;
    // Browser relative, like every other Path / fdir value
    outDir = extractDir.substr(MountPoint.length());

    return true;

}
