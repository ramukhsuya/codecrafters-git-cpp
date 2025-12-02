#include <iostream>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include <sstream>
#include <cstring>
#include <iomanip>
#include <algorithm>
#include <ctime> 
#include <zlib.h>
#include <openssl/sha.h>

namespace fs = std::filesystem;

// --- Helper: Decompress Zlib ---
std::string zlib_decompress(const std::string& data) {
    z_stream zs;
    memset(&zs, 0, sizeof(zs));
    if (inflateInit(&zs) != Z_OK) throw std::runtime_error("inflateInit failed");

    zs.next_in = (Bytef*)data.data();
    zs.avail_in = data.size();

    int ret;
    char outbuffer[32768];
    std::string outstring;

    do {
        zs.next_out = (Bytef*)outbuffer;
        zs.avail_out = sizeof(outbuffer);
        ret = inflate(&zs, 0);
        if (outstring.size() < zs.total_out) {
            outstring.append(outbuffer, zs.total_out - outstring.size());
        }
    } while (ret == Z_OK);

    inflateEnd(&zs);
    return outstring;
}

// --- Helper: Compress Zlib ---
std::string zlib_compress(const std::string& data) {
    z_stream zs;
    memset(&zs, 0, sizeof(zs));
    if (deflateInit(&zs, Z_DEFAULT_COMPRESSION) != Z_OK) throw std::runtime_error("deflateInit failed");

    zs.next_in = (Bytef*)data.data();
    zs.avail_in = data.size();

    int ret;
    char outbuffer[32768];
    std::string outstring;

    do {
        zs.next_out = (Bytef*)outbuffer;
        zs.avail_out = sizeof(outbuffer);
        ret = deflate(&zs, Z_FINISH);
        if (outstring.size() < zs.total_out) {
            outstring.append(outbuffer, zs.total_out - outstring.size());
        }
    } while (ret == Z_OK);

    deflateEnd(&zs);
    return outstring;
}

// --- Helper: SHA-1 (Hex) ---
std::string calculate_sha1_hex(const std::string& input) {
    unsigned char hash[SHA_DIGEST_LENGTH];
    SHA1((unsigned char*)input.c_str(), input.size(), hash);
    std::stringstream ss;
    ss << std::hex << std::setfill('0');
    for (int i = 0; i < SHA_DIGEST_LENGTH; i++) ss << std::setw(2) << (int)hash[i];
    return ss.str();
}

// --- Helper: Convert Hex String to Raw Bytes (For Trees) ---
std::string hex_to_bytes(const std::string& hex) {
    std::string bytes;
    for (unsigned int i = 0; i < hex.length(); i += 2) {
        std::string byteString = hex.substr(i, 2);
        char byte = (char)strtol(byteString.c_str(), NULL, 16);
        bytes.push_back(byte);
    }
    return bytes;
}

// --- Helper: Write Object to Disk ---
// This handles the header, hashing, compressing, and file writing for ANY object type
std::string write_object_to_disk(const std::string& content, const std::string& type) {
    // 1. Create Header: "type size\0"
    std::string header = type + " " + std::to_string(content.size()) + '\0';
    std::string store = header + content;

    // 2. Hash
    std::string sha1_hex = calculate_sha1_hex(store);

    // 3. Compress
    std::string compressed = zlib_compress(store);

    // 4. Write
    fs::path dir = fs::path(".git/objects") / sha1_hex.substr(0, 2);
    fs::create_directories(dir);
    std::ofstream out(dir / sha1_hex.substr(2), std::ios::binary);
    out.write(compressed.c_str(), compressed.size());

    return sha1_hex;
}

// --- Helper: Write Blob (Wrapper) ---
std::string write_blob(const fs::path& file_path) {
    std::ifstream file(file_path, std::ios::binary);
    std::stringstream buffer;
    buffer << file.rdbuf();
    return write_object_to_disk(buffer.str(), "blob");
}

struct TreeEntry {
    std::string mode;
    std::string name;
    std::string sha1_hex;
    bool operator<(const TreeEntry& other) const { return name < other.name; }
};

std::string write_tree_recursive(const fs::path& current_path) {
    std::vector<TreeEntry> entries;
    for (const auto& entry : fs::directory_iterator(current_path)) {
        std::string name = entry.path().filename().string();
        if (name == ".git") continue;

        TreeEntry tree_entry;
        tree_entry.name = name;

        if (entry.is_directory()) {
            tree_entry.mode = "40000";
            tree_entry.sha1_hex = write_tree_recursive(entry.path());
        } else {
            tree_entry.mode = "100644"; 
            if ((fs::status(entry.path()).permissions() & fs::perms::owner_exec) != fs::perms::none) {
                 tree_entry.mode = "100755";
            }
            tree_entry.sha1_hex = write_blob(entry.path());
        }
        entries.push_back(tree_entry);
    }
    std::sort(entries.begin(), entries.end());

    std::string tree_content;
    for (const auto& entry : entries) {
        tree_content += entry.mode + " " + entry.name + '\0';
        tree_content += hex_to_bytes(entry.sha1_hex);
    }
    
    // Use the generic helper
    return write_object_to_disk(tree_content, "tree");
}

int main(int argc, char *argv[])
{
    std::cout << std::unitbuf;
    std::cerr << std::unitbuf;

    if (argc < 2) return EXIT_FAILURE;
    std::string command = argv[1];

    if (command == "init") {
        try {
            fs::create_directories(".git/objects");
            fs::create_directories(".git/refs");
            std::ofstream headFile(".git/HEAD");
            if (headFile.is_open()) {
                headFile << "ref: refs/heads/main\n";
                headFile.close();
            }
            std::cout << "Initialized git directory\n";
        } catch (const fs::filesystem_error& e) {
            std::cerr << e.what() << '\n';
            return EXIT_FAILURE;
        }
    } 
    else if (command == "cat-file") {
        if (argc < 4 || std::string(argv[2]) != "-p") return EXIT_FAILURE;
        std::string hash = argv[3];
        fs::path object_path = fs::path(".git/objects") / hash.substr(0, 2) / hash.substr(2);
        std::ifstream file(object_path, std::ios::binary);
        if (!file.is_open()) return EXIT_FAILURE;
        std::stringstream buffer;
        buffer << file.rdbuf();
        try {
            std::string decompressed = zlib_decompress(buffer.str());
            size_t null_pos = decompressed.find('\0');
            std::cout.write(decompressed.c_str() + null_pos + 1, decompressed.size() - null_pos - 1);
        } catch (...) { return EXIT_FAILURE; }
    }
    else if (command == "hash-object") {
        if (argc < 4 || std::string(argv[2]) != "-w") return EXIT_FAILURE;
        fs::path file_path = argv[3];
        std::cout << write_blob(file_path) << "\n";
    }
    else if (command == "ls-tree") {
        if (argc < 4 || std::string(argv[2]) != "--name-only") return EXIT_FAILURE;
        std::string hash = argv[3];
        fs::path object_path = fs::path(".git/objects") / hash.substr(0, 2) / hash.substr(2);
        std::ifstream file(object_path, std::ios::binary);
        std::stringstream buffer;
        buffer << file.rdbuf();
        try {
            std::string decompressed = zlib_decompress(buffer.str());
            size_t current_pos = decompressed.find('\0') + 1;
            while (current_pos < decompressed.size()) {
                size_t space_pos = decompressed.find(' ', current_pos);
                size_t null_pos = decompressed.find('\0', space_pos + 1);
                std::string name = decompressed.substr(space_pos + 1, null_pos - (space_pos + 1));
                std::cout << name << "\n";
                current_pos = null_pos + 1 + 20; 
            }
        } catch (...) { return EXIT_FAILURE; }
    }
    else if (command == "write-tree") {
        try {
            std::cout << write_tree_recursive(fs::current_path()) << "\n";
        } catch (const std::exception& e) {
            std::cerr << e.what() << '\n';
            return EXIT_FAILURE;
        }
    }
    // --- NEW: commit-tree command ---
    else if (command == "commit-tree") {
        if (argc < 3) return EXIT_FAILURE;
        
        std::string tree_sha = argv[2];
        std::string parent_sha;
        std::string message;

        // Parse arguments: -p <parent> and -m <message>
        for (int i = 3; i < argc; ++i) {
            std::string arg = argv[i];
            if (arg == "-p" && i + 1 < argc) {
                parent_sha = argv[++i];
            } else if (arg == "-m" && i + 1 < argc) {
                message = argv[++i];
            }
        }

        // Get current timestamp
        std::time_t now = std::time(nullptr);
        std::string timestamp = std::to_string(now) + " +0000";
        std::string author = "Your Name <you@example.com>";

        // Build the Commit Content (Text-based!)
        std::stringstream ss;
        ss << "tree " << tree_sha << "\n";
        if (!parent_sha.empty()) {
            ss << "parent " << parent_sha << "\n";
        }
        ss << "author " << author << " " << timestamp << "\n";
        ss << "committer " << author << " " << timestamp << "\n";
        ss << "\n"; // Blank line between headers and message
        ss << message << "\n";

        // Save it using our generic helper
        std::cout << write_object_to_disk(ss.str(), "commit") << "\n";
    }
    else {
        std::cerr << "Unknown command " << command << '\n';
        return EXIT_FAILURE;
    }

    return EXIT_SUCCESS;
}