#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace fs = std::filesystem;

struct PayloadFile {
    fs::path source;
    std::string destination;
};

std::string ToUtf8(const fs::path& path)
{
    const auto value = path.generic_u8string();
    return std::string(reinterpret_cast<const char*>(value.data()), value.size());
}

void WriteU32(std::ostream& output, std::uint32_t value)
{
    for (unsigned int shift = 0; shift < 32; shift += 8)
    {
        output.put(static_cast<char>((value >> shift) & 0xff));
    }
}

void WriteU64(std::ostream& output, std::uint64_t value)
{
    for (unsigned int shift = 0; shift < 64; shift += 8)
    {
        output.put(static_cast<char>((value >> shift) & 0xff));
    }
}

void AddDirectory(const fs::path& source, const std::string& destination,
    std::vector<PayloadFile>& files)
{
    if (!fs::is_directory(source))
    {
        throw std::runtime_error("Payload directory does not exist: " + source.string());
    }

    for (const auto& entry : fs::recursive_directory_iterator(source))
    {
        if (entry.is_regular_file())
        {
            const auto relative = fs::relative(entry.path(), source);
            files.push_back({entry.path(), destination + "/" + ToUtf8(relative)});
        }
    }
}

int main(int argc, char** argv)
{
    try
    {
        if (argc < 4)
        {
            throw std::runtime_error(
                "Usage: klyro-payload-pack <output> <client.exe> <assets> [destination=source ...]");
        }

        const fs::path outputPath = argv[1];
        const fs::path clientExecutable = argv[2];
        const fs::path assetsDirectory = argv[3];
        std::vector<PayloadFile> files;

        if (!fs::is_regular_file(clientExecutable))
        {
            throw std::runtime_error("Client executable does not exist: " + clientExecutable.string());
        }
        files.push_back({clientExecutable, "klyro-client.exe"});
        AddDirectory(assetsDirectory, "assets", files);
        for (int index = 4; index < argc; ++index)
        {
            const std::string spec = argv[index];
            const std::size_t separator = spec.find('=');
            if (separator == std::string::npos || separator == 0
                || separator + 1 >= spec.size())
            {
                throw std::runtime_error("Invalid extra file entry: " + spec);
            }
            const std::string destination = spec.substr(0, separator);
            const fs::path source = spec.substr(separator + 1);
            if (fs::is_directory(source))
            {
                AddDirectory(source, destination, files);
            }
            else if (fs::is_regular_file(source))
            {
                files.push_back({source, destination});
            }
            else
            {
                throw std::runtime_error("Payload source does not exist: " + source.string());
            }
        }

        std::sort(files.begin(), files.end(),
            [](const PayloadFile& left, const PayloadFile& right)
            {
                return left.destination < right.destination;
            });

        if (files.size() > UINT32_MAX)
        {
            throw std::runtime_error("Payload contains too many files");
        }

        std::ofstream output(outputPath, std::ios::binary | std::ios::trunc);
        if (!output)
        {
            throw std::runtime_error("Could not create payload archive: " + outputPath.string());
        }

        output.write("KLYROPK1", 8);
        WriteU32(output, static_cast<std::uint32_t>(files.size()));
        for (const auto& file : files)
        {
            const auto nameLength = file.destination.size();
            const auto fileSize = fs::file_size(file.source);
            if (nameLength == 0 || nameLength > UINT32_MAX)
            {
                throw std::runtime_error("Invalid payload path length: " + file.destination);
            }

            WriteU32(output, static_cast<std::uint32_t>(nameLength));
            WriteU64(output, fileSize);
            output.write(file.destination.data(), static_cast<std::streamsize>(nameLength));

            std::ifstream input(file.source, std::ios::binary);
            if (!input)
            {
                throw std::runtime_error("Could not read payload file: " + file.source.string());
            }
            std::vector<char> buffer(1024 * 1024);
            std::uint64_t remaining = fileSize;
            while (remaining > 0)
            {
                const auto chunk = static_cast<std::streamsize>(
                    std::min<std::uint64_t>(remaining, buffer.size()));
                input.read(buffer.data(), chunk);
                if (input.gcount() != chunk)
                {
                    throw std::runtime_error("Failed while reading payload file: " + file.source.string());
                }
                output.write(buffer.data(), chunk);
                if (!output)
                {
                    throw std::runtime_error("Failed while writing payload file: " + file.source.string());
                }
                remaining -= static_cast<std::uint64_t>(chunk);
            }
        }

        output.flush();
        if (!output)
        {
            throw std::runtime_error("Could not finish writing payload archive");
        }
    }
    catch (const std::exception& error)
    {
        std::cerr << "Klyro payload packer: " << error.what() << '\n';
        return 1;
    }

    return 0;
}
