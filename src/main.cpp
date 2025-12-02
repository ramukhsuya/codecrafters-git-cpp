#include <iostream>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include <sstream>
#include <cstring>
#include <iomanip>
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

// --- Helper: SHA-1 ---
std::string calculate_sha1(const std::string& input) {
    unsigned char hash[SHA_DIGEST_LENGTH];
    SHA1((unsigned char*)input.c_str(), input.size(), hash);
    std::stringstream ss;
    ss << std::hex << std::setfill('0');
    for (int i = 0; i < SHA_DIGEST_LENGTH; i++) ss << std::setw(2) << (int)hash[i];
    return ss.str();
}

int main(int argc, char *argv[])
{
    std::cout << std::unitbuf;
    std::cerr << std::unitbuf;

    if (argc < 2) {
        std::cerr << "No command provided.\n";
        return EXIT_FAILURE;
    }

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
        std::ifstream file(file_path, std::ios::binary);
        std::stringstream buffer;
        buffer << file.rdbuf();
        std::string content = buffer.str();

        std::string header = "blob " + std::to_string(content.size()) + '\0';
        std::string store = header + content;
        std::string sha1_hash = calculate_sha1(store);
        std::string compressed = zlib_compress(store);

        fs::path dir = fs::path(".git/objects") / sha1_hash.substr(0, 2);
        fs::create_directories(dir);
        std::ofstream out(dir / sha1_hash.substr(2), std::ios::binary);
        out.write(compressed.c_str(), compressed.size());
        std::cout << sha1_hash << "\n";
    }
    // --- NEW: ls-tree command ---
    else if (command == "ls-tree") {
        if (argc < 4 || std::string(argv[2]) != "--name-only") {
            std::cerr << "Usage: git ls-tree --name-only <tree_sha>\n";
            return EXIT_FAILURE;
        }

        std::string hash = argv[3];
        fs::path object_path = fs::path(".git/objects") / hash.substr(0, 2) / hash.substr(2);

        std::ifstream file(object_path, std::ios::binary);
        if (!file.is_open()) {
            std::cerr << "Error: Object not found\n";
            return EXIT_FAILURE;
        }
        std::stringstream buffer;
        buffer << file.rdbuf();

        try {
            // 1. Decompress
            std::string decompressed = zlib_decompress(buffer.str());

            // 2. Skip the Header (e.g., "tree 123\0")
            // We search for the first null byte which ends the header.
            size_t current_pos = decompressed.find('\0'); 
            if (current_pos == std::string::npos) return EXIT_FAILURE;
            
            // Move 1 step past the header's null byte to start reading entries
            current_pos++; 

            // 3. Loop through entries
            while (current_pos < decompressed.size()) {
                // Format: <mode> <name>\0<20_byte_sha>

                // A. Find the space after <mode>
                size_t space_pos = decompressed.find(' ', current_pos);
                if (space_pos == std::string::npos) break;

                // B. Find the null byte after <name>
                size_t null_pos = decompressed.find('\0', space_pos + 1);
                if (null_pos == std::string::npos) break;

                // C. Extract the Name
                std::string name = decompressed.substr(space_pos + 1, null_pos - (space_pos + 1));
                std::cout << name << "\n";

                // D. Advance the pointer
                // We are currently at 'null_pos'.
                // The SHA is exactly 20 bytes long starting immediately after.
                // So the NEXT entry starts at: null_pos + 1 (past null) + 20 (past SHA)
                current_pos = null_pos + 1 + 20; 
            }

        } catch (const std::exception& e) {
            std::cerr << e.what() << '\n';
            return EXIT_FAILURE;
        }
    }
    else {
        std::cerr << "Unknown command " << command << '\n';
        return EXIT_FAILURE;
    }

    return EXIT_SUCCESS;
}