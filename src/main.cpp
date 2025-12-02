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

// --- Helper: Decompress Zlib (From Stage 2) ---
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

// --- NEW Helper: Compress Zlib ---
std::string zlib_compress(const std::string& data) {
    z_stream zs;
    memset(&zs, 0, sizeof(zs));
    
    // level 1 is fast, 9 is best compression. Git usually defaults to Z_BEST_SPEED (1) or Z_DEFAULT_COMPRESSION (-1)
    if (deflateInit(&zs, Z_DEFAULT_COMPRESSION) != Z_OK) {
        throw std::runtime_error("deflateInit failed");
    }

    zs.next_in = (Bytef*)data.data();
    zs.avail_in = data.size();

    int ret;
    char outbuffer[32768];
    std::string outstring;

    // Retrieve the compressed bytes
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

// --- NEW Helper: Calculate SHA-1 Hash ---
std::string calculate_sha1(const std::string& input) {
    unsigned char hash[SHA_DIGEST_LENGTH];
    SHA1((unsigned char*)input.c_str(), input.size(), hash);

    std::stringstream ss;
    ss << std::hex << std::setfill('0');
    for (int i = 0; i < SHA_DIGEST_LENGTH; i++) {
        ss << std::setw(2) << (int)hash[i];
    }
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
        if (argc < 4 || std::string(argv[2]) != "-p") {
            std::cerr << "Usage: git cat-file -p <blob_sha>\n";
            return EXIT_FAILURE;
        }
        std::string hash = argv[3];
        std::string dir_name = hash.substr(0, 2);
        std::string file_name = hash.substr(2);
        fs::path object_path = fs::path(".git/objects") / dir_name / file_name;

        if (!fs::exists(object_path)) {
            std::cerr << "Error: Object not found\n";
            return EXIT_FAILURE;
        }

        std::ifstream file(object_path, std::ios::binary);
        std::stringstream buffer;
        buffer << file.rdbuf();

        try {
            std::string decompressed = zlib_decompress(buffer.str());
            size_t null_pos = decompressed.find('\0');
            std::cout.write(decompressed.c_str() + null_pos + 1, decompressed.size() - null_pos - 1);
        } catch (const std::exception& e) {
            std::cerr << e.what() << '\n';
            return EXIT_FAILURE;
        }
    }
    // --- NEW: hash-object command ---
    else if (command == "hash-object") {
        if (argc < 4 || std::string(argv[2]) != "-w") {
            std::cerr << "Usage: git hash-object -w <file>\n";
            return EXIT_FAILURE;
        }

        fs::path file_path = argv[3];
        
        // 1. Read the file content
        std::ifstream file(file_path, std::ios::binary);
        if (!file.is_open()) {
            std::cerr << "Could not open file: " << file_path << "\n";
            return EXIT_FAILURE;
        }
        std::stringstream buffer;
        buffer << file.rdbuf();
        std::string content = buffer.str();

        // 2. Prepare the "Blob" content: "blob <size>\0<content>"
        std::string header = "blob " + std::to_string(content.size()) + '\0';
        std::string store = header + content;

        // 3. Calculate SHA-1 Hash (On the UNCOMPRESSED data)
        std::string sha1_hash = calculate_sha1(store);

        // 4. Compress the data (Header + Content)
        std::string compressed_content = zlib_compress(store);

        // 5. Write to .git/objects/xx/yyyy...
        std::string dir_name = sha1_hash.substr(0, 2);
        std::string file_name = sha1_hash.substr(2);
        fs::path object_dir = fs::path(".git/objects") / dir_name;
        fs::path object_path = object_dir / file_name;

        try {
            fs::create_directories(object_dir);
            std::ofstream out_file(object_path, std::ios::binary);
            out_file.write(compressed_content.c_str(), compressed_content.size());
            out_file.close();
        } catch (const std::exception& e) {
            std::cerr << "Failed to write object: " << e.what() << "\n";
            return EXIT_FAILURE;
        }

        // 6. Print the hash to stdout
        std::cout << sha1_hash << "\n";
    }
    else {
        std::cerr << "Unknown command " << command << '\n';
        return EXIT_FAILURE;
    }

    return EXIT_SUCCESS;
}