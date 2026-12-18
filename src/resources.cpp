#include "resources.h"

#include <cstdio>
#include <filesystem>
#include <SDL.h>

#ifdef ANDROID
#include <jni.h>
#include <android/asset_manager.h>
#include <android/asset_manager_jni.h>
#endif

PVector<ResourceProvider> resourceProviders;

namespace
{
// Try to sanitize resource paths.
bool isSafeResourcePath(const string& path)
{
    // Empty path is safe, just useless.
    if (path.length() == 0) return true;

    // Reject paths containing NUL. Should already be handled, but SDL only
    // fixed its handling of NUL characters/NULL paths in 3.3.
    for (unsigned int n = 0; n < path.length(); n++)
        if (path[n] == '\0') return false;

    // Reject absolute paths (/home/user/... , \\Users\ ...)
    if (path[0] == '/' || path[0] == '\\') return false;

    // Reject Windows drive paths (C:\Windows ...)
    if (path.length() >= 2 && path[1] == ':' &&
        ((path[0] >= 'a' && path[0] <= 'z') || (path[0] >= 'A' && path[0] <= 'Z')))
        return false;

    // Reject paths that attempt to escape to a parent directory via ..
    unsigned int start = 0;
    while (start <= path.length())
    {
        unsigned int end = start;
        while (end < path.length() && path[end] != '/' && path[end] != '\\')
            end++;
        if (end - start == 2 && path[start] == '.' && path[start + 1] == '.')
            return false;
        if (end == path.length()) break;
        start = end + 1;
    }

    return true;
}

#ifndef ANDROID
// Given a directory root, allow path only if it's actually inside root.
bool isPathInside(const std::filesystem::path& root, const std::filesystem::path& path)
{
    auto root_it = root.begin();
    auto path_it = path.begin();

    for (; root_it != root.end(); ++root_it, ++path_it)
        if (path_it == path.end() || *path_it != *root_it) return false;

    return true;
}
#endif
}

ResourceProvider::ResourceProvider()
{
    resourceProviders.push_back(this);
}

bool ResourceProvider::searchMatch(const string name, const string searchPattern)
{
    std::vector<string> parts = searchPattern.split("*");
    int pos = 0;
    if (parts[0].length() > 0)
    {
        if (name.find(parts[0]) != 0)
            return false;
    }
    for(unsigned int n=1; n<parts.size(); n++)
    {
        int offset = name.find(parts[n], pos);
        if (offset < 0)
            return false;
        pos = offset + static_cast<int>(parts[n].length());
    }
    return pos == static_cast<int>(name.length());
}

string ResourceStream::readLine()
{
    string ret;
    char c;
    while(true)
    {
        if (read(&c, 1) < 1)
            return ret;
        if (c == '\n')
            return ret;
        ret += string(c);
    }
}

string ResourceStream::readAll()
{
    string result;
    result.resize(getSize());
    read(result.data(), result.size());
    return result;
}

class FileResourceStream : public ResourceStream
{
    SDL_RWops *io;
    size_t size = 0;
public:
    FileResourceStream(string filename)
    {
#ifndef ANDROID
        std::error_code ec;
        if(!std::filesystem::is_regular_file(filename.c_str(), ec))
        {
            //Error code "no such file or directory" thrown really often, so no trace here
            //not to spam the log
            io = nullptr;
        }
        else
            io = SDL_RWFromFile(filename.c_str(), "rb");
#else
       //Android reads from the assets bundle, so we cannot check if the file exists and is a regular file
       io = SDL_RWFromFile(filename.c_str(), "rb");
#endif
    }

    virtual ~FileResourceStream()
    {
        if (io)
            io->close(io);
    }
    
    bool isOpen()
    {
        return io != nullptr;
    }
    
    virtual size_t read(void* data, size_t size) override
    {
        return io->read(io, data, 1, size);
    }
    virtual size_t seek(size_t position) override
    {
        auto offset = io->seek(io, position, RW_SEEK_SET);
        SDL_assert(offset != -1);
        return static_cast<size_t>(offset);
    }
    virtual size_t tell() override
    {
        auto offset = io->seek(io, 0, RW_SEEK_CUR);
        SDL_assert(offset != -1);
        return static_cast<size_t>(offset);
    }
    virtual size_t getSize() override
    {
        if (size == 0) {
            size_t cur = tell();
            auto end_offset = io->seek(io, 0, RW_SEEK_END);
            SDL_assert(end_offset != -1);
            size = static_cast<size_t>(end_offset);
            seek(cur);
        }
        return size;
    }
};


DirectoryResourceProvider::DirectoryResourceProvider(string basepath)
{
    this->basepath = basepath.rstrip("\\/");
}

P<ResourceStream> DirectoryResourceProvider::getResourceStream(string filename)
{
    // Confirm that the path is valid, reject and debug log if not.
    if (!isSafeResourcePath(filename))
    {
        LOG(Debug, "Rejected unsafe resource path: ", filename);
        return nullptr;
    }

    string resource_path = basepath + "/" + filename;
#ifndef ANDROID
    // Resolve the path, debug log if unresolvable.
    std::error_code ec;
    std::filesystem::path root = std::filesystem::canonical(std::filesystem::path(basepath.c_str()), ec);
    if (ec) return nullptr;

    std::filesystem::path resolved = std::filesystem::canonical(root / std::filesystem::path(filename.c_str()), ec);
    if (ec)
    {
        LOG(Debug, "Failed resource lookup: ", filename, ", error: ", ec.message());
        return nullptr;
    }

    // If the resolved path isn't inside the resource root, reject and debug log it.
    if (!isPathInside(root, resolved))
    {
        LOG(Debug, "Rejected resource path outside provider directory: ", filename);
        return nullptr;
    }

    // Hooray, at least it's not a terrible path.
    resource_path = resolved.u8string();
#endif

    // Open the validated path as a resource stream. If that fails, log it.
    P<FileResourceStream> stream = new FileResourceStream(resource_path);
    if (stream->isOpen()) return stream;

    LOG(Error, "Couldn't open resource path as a stream: ", filename);
    return nullptr;
}

std::vector<string> DirectoryResourceProvider::findResources(string searchPattern)
{
    std::vector<string> found_files;
#if defined(ANDROID)
    //Limitation : 
    //As far as I know, Android NDK won't provide a way to list subdirectories
    //So we will only list files in the first level directory 
    static jobject asset_manager_jobject;
    static AAssetManager* asset_manager = nullptr;
    if (!asset_manager)
    {
        JNIEnv* env = (JNIEnv*)SDL_AndroidGetJNIEnv();
        jobject activity = (jobject)SDL_AndroidGetActivity();
        jclass clazz(env->GetObjectClass(activity));
        jmethodID method_id = env->GetMethodID(clazz, "getAssets", "()Landroid/content/res/AssetManager;");
        asset_manager_jobject = env->CallObjectMethod(activity, method_id);
        asset_manager = AAssetManager_fromJava(env, asset_manager_jobject);

        env->DeleteLocalRef(activity);
        env->DeleteLocalRef(clazz);
    }

    if(asset_manager)
    {
        int idx = searchPattern.rfind("/");
        string forced_path = basepath;
        string prefix = "";
        if (idx > -1)
        {
            prefix = searchPattern.substr(0, idx);
            forced_path += "/" + prefix;
            prefix += "/";
        }
        AAssetDir* dir = AAssetManager_openDir(asset_manager, (forced_path).c_str());
        if (dir)
        {
            const char* filename;
            while ((filename = AAssetDir_getNextFileName(dir)) != nullptr)
            {
                if (searchMatch(prefix + filename, searchPattern))
                    found_files.push_back(prefix + filename);
            }
            AAssetDir_close(dir);
        }
    }
#else
    namespace fs = std::filesystem;

    const fs::path root{ basepath.data() };
    constexpr auto traversal_options{ fs::directory_options::follow_directory_symlink | fs::directory_options::skip_permission_denied };
    std::error_code error_code{};
    for (const auto& entry : fs::recursive_directory_iterator(root, traversal_options, error_code))
    {
        if (!error_code)
        {
            // Use relative generic paths (ie forward slashes)
            // In case caller want to pattern match with a folder.
            auto relative_path = entry.path().lexically_relative(root).generic_u8string();
            if (!entry.is_directory() && searchMatch(relative_path, searchPattern))
                found_files.push_back(relative_path);
        }
        else
            LOG(Warning, entry.path().u8string(), " encountered an error: ", error_code.message());
    }
#endif
    return found_files;
}

P<ResourceStream> getResourceStream(string filename)
{
    // Attempt to validate the resource path.
    if (!isSafeResourcePath(filename))
    {
        LOG(Debug, "Rejected unsafe resource path: ", filename);
        return nullptr;
    }

    // Attempt to retrieve the resource.
    foreach (ResourceProvider, rp, resourceProviders)
    {
        P<ResourceStream> stream = rp->getResourceStream(filename);
        if (stream) return stream;
    }
    return NULL;
}

std::vector<string> findResources(string searchPattern)
{
    std::vector<string> foundFiles;
    foreach(ResourceProvider, rp, resourceProviders)
    {
        std::vector<string> res = rp->findResources(searchPattern);
        foundFiles.insert(foundFiles.end(), res.begin(), res.end());
    }
    return foundFiles;
}
