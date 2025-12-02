#include <iostream>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include <sstream>
#include <zlib.h> // <--- REQUIRED for decompression

namespace fs = std::filesystem;

// --- Helper: Decompress Zlib Data ---
std::string zlib_decompress(const std::string& data) {
    z_stream zs;                        // z_stream is a struct from zlib.h
    memset(&zs, 0, sizeof(zs));

    if (inflateInit(&zs) != Z_OK) {
        throw std::runtime_error("inflateInit failed while decompressing.");
    }

    zs.next_in = (Bytef*)data.data();
    zs.avail_in = data.size();

    int ret;
    char outbuffer[32768];
    std::string outstring;

    // Retrieve the decompressed bytes 32KB at a time
    do {
        zs.next_out = (Bytef*)outbuffer;
        zs.avail_out = sizeof(outbuffer);

        ret = inflate(&zs, 0);

        if (outstring.size() < zs.total_out) {
            outstring.append(outbuffer, zs.total_out - outstring.size());
        }

    } while (ret == Z_OK);

    inflateEnd(&zs);

    if (ret != Z_STREAM_END) {
        throw std::runtime_error("Exception during zlib decompression: " + std::to_string(ret));
    }

    return outstring;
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
        // ... (Keep your existing init code here) ...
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
    // --- NEW: cat-file command ---
    else if (command == "cat-file") {
        if (argc < 4 || std::string(argv[2]) != "-p") {
            std::cerr << "Usage: git cat-file -p <blob_sha>\n";
            return EXIT_FAILURE;
        }

        std::string hash = argv[3];

        // 1. Construct the path: .git/objects/xx/yyyyyy...
        std::string dir_name = hash.substr(0, 2);
        std::string file_name = hash.substr(2);
        fs::path object_path = fs::path(".git/objects") / dir_name / file_name;

        // 2. Read the compressed file
        std::ifstream file(object_path, std::ios::binary);
        if (!file.is_open()) {
            std::cerr << "Error: Object " << hash << " not found.\n";
            return EXIT_FAILURE;
        }

        // Read the whole file into a string
        std::stringstream buffer;
        buffer << file.rdbuf();
        std::string compressed_content = buffer.str();

        // 3. Decompress
        try {
            std::string decompressed = zlib_decompress(compressed_content);

            // 4. Parse the header: "blob <size>\0<content>"
            // Find the first null byte '\0'
            size_t null_pos = decompressed.find('\0');
            if (null_pos == std::string::npos) {
                std::cerr << "Error: Malformed blob object.\n";
                return EXIT_FAILURE;
            }

            // The content starts immediately after the null byte
            std::string content = decompressed.substr(null_pos + 1);

            // 5. Print content (Use 'write' to strictly avoid adding extra newlines)
            std::cout.write(content.c_str(), content.size());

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