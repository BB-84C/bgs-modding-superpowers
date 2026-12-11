#include "bgs_scene/core.hpp"

#include <windows.h>
#include <algorithm>
#include <array>
#include <climits>
#include <cwctype>
#include <limits>

namespace bgs::scene {
namespace fs = std::filesystem;
namespace {
struct Handle {
    HANDLE value{INVALID_HANDLE_VALUE};
    explicit Handle(HANDLE h) : value(h) {}
    ~Handle() { if (value != INVALID_HANDLE_VALUE) CloseHandle(value); }
    Handle(const Handle&) = delete;
};
[[noreturn]] void fail(std::string code, std::string message, const fs::path& path, DWORD error = GetLastError()) {
    throw Error(std::move(code),std::move(message),Json::Object{{"path",path_to_utf8(path)},{"win32",error}});
}
char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a'-'A')) : c; }
bool reserved(std::string_view part) {
    auto stem = part.substr(0,part.find('.'));
    // Win32 also treats spaces before the extension as part of DOS aliases.
    while (!stem.empty() && stem.back() == ' ') stem.remove_suffix(1);
    if (stem == "con" || stem == "prn" || stem == "aux" || stem == "nul" || stem == "conin$" || stem == "conout$") return true;
    if (stem.size() == 4 && (stem.starts_with("com") || stem.starts_with("lpt")) && stem[3] >= '0' && stem[3] <= '9') return true;
    // Windows reserves superscript 1, 2 and 3 in COM/LPT names as well.
    if (stem.starts_with("com") || stem.starts_with("lpt")) {
        auto tail = stem.substr(3);
        if (tail == "\xc2\xb9" || tail == "\xc2\xb2" || tail == "\xc2\xb3") return true;
    }
    return false;
}
bool equal_component(const fs::path& a, const fs::path& b) {
    const auto& x=a.native(); const auto& y=b.native();
    if (x.size() > INT_MAX || y.size() > INT_MAX) return false;
    return CompareStringOrdinal(x.data(),static_cast<int>(x.size()),y.data(),static_cast<int>(y.size()),TRUE) == CSTR_EQUAL;
}
// Physical paths have two representations, with one identity: ordinary DOS/UNC
// for storage/reporting/comparison, extended DOS/UNC for ALL filesystem calls.
// Never apply this conversion to a logical resource path before validation.
fs::path ordinary_namespace(const fs::path& path) {
    auto text=path.native();
    std::replace(text.begin(),text.end(),L'/',L'\\');
    if (text.find(L'\0') != std::wstring::npos) fail("unsafe_path","NUL in physical path",path,0);
    auto drive_absolute=[](std::wstring_view value) {
        return value.size() >= 3 && ((value[0] >= L'A' && value[0] <= L'Z') || (value[0] >= L'a' && value[0] <= L'z')) &&
            value[1] == L':' && value[2] == L'\\';
    };
    if (text.starts_with(L"\\\\?\\")) {
        const auto tail=std::wstring_view(text).substr(4);
        if (tail.size() >= 4 && CompareStringOrdinal(tail.data(),4,L"UNC\\",4,TRUE) == CSTR_EQUAL)
            text=L"\\\\" + std::wstring(tail.substr(4));
        else if (drive_absolute(tail)) text=std::wstring(tail);
        else fail("unsafe_path","Only DOS/UNC physical namespaces are supported",path,0);
    }
    if (text.starts_with(L"\\\\.\\") || text.starts_with(L"\\??\\") || text.starts_with(L"\\\\?\\"))
        fail("unsafe_path","Device namespace is not a physical resource path",path,0);
    return fs::path(text);
}
fs::path absolute_physical(const fs::path& path) {
    const auto normal=ordinary_namespace(path);
    // Preserve an absolute caller's component sequence for no_reparse: resolving
    // link/.. first would hide the link. api_path normalizes only at the call.
    if (normal.is_absolute()) return normal;
    std::error_code ec;
    auto result=fs::absolute(normal,ec);
    if (ec || !result.is_absolute()) fail("io_error","Cannot make absolute path",path,static_cast<DWORD>(ec.value()));
    return result;
}
fs::path api_path(const fs::path& path) {
    // Extended Win32 paths do not resolve dot components or forward slashes.
    // no_reparse checks the original component sequence BEFORE canonical use.
    const auto normal=absolute_physical(path).lexically_normal().native();
    const auto text=normal.starts_with(L"\\\\") ? L"\\\\?\\UNC\\" + normal.substr(2) : L"\\\\?\\" + normal;
    if (text.size() >= 32767) fail("resource_limit","Physical path exceeds Windows namespace length",path,0);
    return fs::path(text);
}
bool exists_any(const fs::path& path) {
    const auto attrs = GetFileAttributesW(api_path(path).c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES) return true;
    const auto error = GetLastError();
    if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) return false;
    fail("io_error","Cannot inspect path",path,error);
}
void no_reparse(const fs::path& path) {
    const auto absolute=absolute_physical(path);
    fs::path current;
    for (const auto& part : absolute) {
        current /= part;
        // "C:" by itself is a drive-relative component, not a filesystem target.
        // A UNC server root is not a share; inspect from the share component.
        if (current == absolute.root_name() ||
            (absolute.root_name().native().starts_with(L"\\\\") && current == absolute.root_path())) continue;
        const auto attrs=GetFileAttributesW(api_path(current).c_str());
        if (attrs == INVALID_FILE_ATTRIBUTES) fail("io_error","Cannot inspect path component",current);
        if (attrs & FILE_ATTRIBUTE_REPARSE_POINT) fail("unsafe_path","Reparse path is not allowed",current,0);
    }
}
fs::path handle_path(HANDLE handle);
fs::path canonical_existing(const fs::path& path) {
    const auto absolute=absolute_physical(path);
    // Check before normalization or handle resolution can hide a junction,
    // including an intermediate junction followed by a dotdot component.
    no_reparse(absolute);
    Handle handle(CreateFileW(api_path(absolute).c_str(),FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
    if (handle.value == INVALID_HANDLE_VALUE) fail("io_error","Cannot canonicalize opened path",path);
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(handle.value,&info)) fail("io_error","Cannot inspect canonical path",path);
    if (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) fail("unsafe_path","Reparse path is not allowed",path,0);
    const auto result=handle_path(handle.value);
    no_reparse(result);
    return result;
}
fs::path handle_path(HANDLE handle) {
    const auto size=GetFinalPathNameByHandleW(handle,nullptr,0,FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    if (!size) throw Error("io_error","Cannot read opened file path");
    std::wstring text(size,L'\0');
    const auto written=GetFinalPathNameByHandleW(handle,text.data(),size,FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    if (!written || written >= size) throw Error("io_error","Cannot read opened file path");
    text.resize(written);
    // Drop only the known DOS/UNC namespace for identity/reporting. Any future
    // filesystem access re-enters api_path(), never an unprefixed Win32 call.
    return ordinary_namespace(fs::path(text)).lexically_normal();
}
BY_HANDLE_FILE_INFORMATION identity(const fs::path& path) {
    Handle handle(CreateFileW(api_path(path).c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
    if (handle.value == INVALID_HANDLE_VALUE) fail("io_error","Cannot open directory identity",path);
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(handle.value,&info)) fail("io_error","Cannot read directory identity",path);
    if (!(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
        fail("unsafe_path","Owned directory identity changed",path,0);
    return info;
}
uint64_t file_id(const BY_HANDLE_FILE_INFORMATION& info) {
    return (uint64_t(info.nFileIndexHigh) << 32) | info.nFileIndexLow;
}
}
std::string normalize_logical_path(std::string_view input) {
    if (!is_valid_utf8(input)) throw Error("unsafe_path","Logical path is not valid UTF-8");
    std::string result(input);
    for (auto& c : result) { if (c == '\\') c='/'; c=lower(c); }
    auto unsafe=[&] { throw Error("unsafe_path","Invalid relative logical path",Json::Object{{"logical_path",result}}); };
    if (result.empty() || result.front() == '/') unsafe();
    for (unsigned char c : result) if (c < 0x20 || c == 0x7f || std::string_view(":*?\"<>|").find(static_cast<char>(c)) != std::string_view::npos) unsafe();
    size_t pos=0;
    while (pos <= result.size()) {
        const auto end=result.find('/',pos);
        const auto part=std::string_view(result).substr(pos,end == std::string::npos ? result.size()-pos : end-pos);
        if (part.empty() || part == "." || part == ".." || part.back() == '.' || part.back() == ' ' || reserved(part)) unsafe();
        if (end == std::string::npos) break;
        pos=end+1;
    }
    return result;
}
std::string normalize_authored_material_path(std::string_view authored) {
    if (!is_valid_utf8(authored)) throw Error("unsafe_path","Authored material path is not UTF-8");
    std::string text(authored);
    for (auto& c : text) { if (c == '\\') c='/'; c=lower(c); }
    size_t start=0;
    while (start < text.size()) {
        auto end=text.find('/',start);
        const auto part=std::string_view(text).substr(start,end == std::string::npos ? text.size()-start : end-start);
        if (part == "materials") return normalize_logical_path(std::string_view(text).substr(start));
        if (end == std::string::npos) break;
        start=end+1;
    }
    throw Error("unsafe_path","Authored material name has no materials component");
}
bool path_is_within(const fs::path& path, const fs::path& root) {
    const auto normal_path=ordinary_namespace(path), normal_root=ordinary_namespace(root);
    if (!normal_path.is_absolute() || !normal_root.is_absolute()) return false;
    const auto p=normal_path.lexically_normal(); const auto r=normal_root.lexically_normal();
    auto pi=p.begin();
    for (auto ri=r.begin(); ri != r.end(); ++ri) {
        if (ri->empty()) continue;
        if (pi == p.end() || !equal_component(*pi,*ri)) return false;
        ++pi;
    }
    return true;
}
FrozenRootProvider::FrozenRootProvider(const fs::path& root, uint64_t max_file_bytes)
    : root_(canonical_existing(root)), max_file_bytes_(max_file_bytes) {
    const auto attrs=GetFileAttributesW(api_path(root_).c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) fail("io_error","Cannot inspect frozen root",root_);
    if (!(attrs & FILE_ATTRIBUTE_DIRECTORY)) fail("unsafe_path","Frozen root must be a directory",root_,0);
    if (!max_file_bytes_) throw Error("invalid_arguments","File byte limit must be positive");
}
bool FrozenRootProvider::contains(std::string_view logical) const {
    const auto path=root_/path_from_utf8(normalize_logical_path(logical));
    if(!exists_any(path))return false;
    no_reparse(path);
    const auto attrs=GetFileAttributesW(api_path(path).c_str());
    if(attrs==INVALID_FILE_ATTRIBUTES)fail("io_error","Cannot inspect required resource",path);
    if(attrs&FILE_ATTRIBUTE_DIRECTORY)fail("unsafe_path","Required resource is not a plain file",path,0);
    return true;
}
std::shared_ptr<const FileData> FrozenRootProvider::read(std::string_view logical) {
    const auto normalized=normalize_logical_path(logical);
    const auto path=root_ / path_from_utf8(normalized);
    if (!exists_any(path)) throw Error("missing_asset","Required resource is missing",Json::Object{{"logical_path",normalized}});
    no_reparse(path);
    const auto canonical=canonical_existing(path);
    if (!path_is_within(canonical,root_)) fail("unsafe_path","Resource escaped frozen root",path,0);
    // Deny writers/deleters for the lifetime of the read and hash. The final
    // handle path is authoritative after opening (not just the earlier check).
    Handle file(CreateFileW(api_path(canonical).c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN,nullptr));
    if (file.value == INVALID_HANDLE_VALUE) fail("io_error","Cannot open required resource",canonical);
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(file.value,&info)) fail("io_error","Cannot inspect opened resource",canonical);
    if (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) fail("unsafe_path","Required resource is not a plain file",canonical,0);
    const auto opened=handle_path(file.value);
    if (!path_is_within(opened,root_) || !path_is_within(opened,canonical) || !path_is_within(canonical,opened))
        fail("unsafe_path","Opened resource path changed",canonical,0);
    const uint64_t size=(uint64_t(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
    if (size > max_file_bytes_ || size > SIZE_MAX) throw Error("resource_limit","Resource exceeds byte limit",Json::Object{{"logical_path",normalized},{"size",size},{"limit",max_file_bytes_}});
    auto result=std::make_shared<FileData>(); result->bytes.resize(static_cast<size_t>(size));
    size_t offset=0;
    while (offset < result->bytes.size()) {
        const auto count=static_cast<DWORD>(std::min<size_t>(result->bytes.size()-offset,16*1024*1024));
        DWORD got{};
        if (!ReadFile(file.value,result->bytes.data()+offset,count,&got,nullptr)) fail("io_error","Resource read failed",canonical);
        if (!got) fail("io_error","Resource shortened during read",canonical,0);
        offset += got;
    }
    result->source={normalized,opened,size,sha256(result->bytes)};
    return result;
}
void FrozenRootProvider::with_mapped_resource(std::string_view logical,
    const std::function<void(const SourceFile&, std::span<const uint8_t>)>& visit) const {
    const auto normalized=normalize_logical_path(logical);
    const auto path=root_ / path_from_utf8(normalized);
    if (!exists_any(path)) throw Error("missing_asset","Required resource is missing",Json::Object{{"logical_path",normalized}});
    no_reparse(path);
    const auto canonical=canonical_existing(path);
    if (!path_is_within(canonical,root_)) fail("unsafe_path","Resource escaped frozen root",path,0);
    // Deny writers/deleters for the lifetime of the read and hash. The final
    // handle path is authoritative after opening (not just the earlier check).
    Handle file(CreateFileW(api_path(canonical).c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN,nullptr));
    if (file.value == INVALID_HANDLE_VALUE) fail("io_error","Cannot open required resource",canonical);
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(file.value,&info)) fail("io_error","Cannot inspect opened resource",canonical);
    if (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) fail("unsafe_path","Required resource is not a plain file",canonical,0);
    const auto opened=handle_path(file.value);
    if (!path_is_within(opened,root_) || !path_is_within(opened,canonical) || !path_is_within(canonical,opened))
        fail("unsafe_path","Opened resource path changed",canonical,0);
    const uint64_t size=(uint64_t(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
    if (size > max_file_bytes_ || size > SIZE_MAX) throw Error("resource_limit","Resource exceeds byte limit",Json::Object{{"logical_path",normalized},{"size",size},{"limit",max_file_bytes_}});
    if (!size) {visit({normalized,opened,0,sha256({})},{});return;}
    const auto mapping=CreateFileMappingW(file.value,nullptr,PAGE_READONLY,0,0,nullptr);
    if (!mapping) fail("io_error","Cannot map frozen resource",opened);
    Handle section(mapping);
    const auto data=MapViewOfFile(section.value,FILE_MAP_READ,0,0,0);
    if(!data) fail("io_error","Cannot view frozen resource",opened);
    struct View { const void* p; ~View(){UnmapViewOfFile(p);} } view{data};
    const std::span<const uint8_t> span(static_cast<const uint8_t*>(data),static_cast<size_t>(size));
    visit({normalized,opened,size,sha256(span)},span);
}
OwnedOutput::OwnedOutput(const fs::path& destination, std::span<const fs::path> protected_inputs) {
    if (destination.empty()) throw Error("unsafe_path","Output path is empty");
    const auto absolute=absolute_physical(destination);
    if (absolute.filename().empty() || absolute == absolute.root_path()) fail("unsafe_path","Output requires a new named directory",destination,0);
    // Apply component rules to the leaf too (ADS, aliases, dot and dotdot).
    (void)normalize_logical_path(path_to_utf8(absolute.filename()));
    const auto parent=canonical_existing(absolute.parent_path());
    if (parent == parent.root_path()) fail("unsafe_path","Output parent cannot be drive/share root",parent,0);
    destination_=parent / absolute.filename();
    for (const auto& input : protected_inputs) {
        const auto safe=canonical_existing(input);
        if (path_is_within(destination_,safe) || path_is_within(safe,destination_))
            fail("unsafe_path","Output overlaps protected input",destination_,0);
    }
    if (exists_any(destination_)) fail("output_exists","Output already exists",destination_,0);
    staging_=parent / path_from_utf8(".bgs-scene-stage-" + unique_token());
    if (!CreateDirectoryW(api_path(staging_).c_str(),nullptr)) fail("io_error","Cannot create staging directory",staging_);
    try {
        const auto info=identity(staging_); staging_id_=file_id(info); staging_volume_=info.dwVolumeSerialNumber;
    } catch (...) { RemoveDirectoryW(api_path(staging_).c_str()); throw; }
}
OwnedOutput::~OwnedOutput() noexcept {
    try { cleanup(); } catch (...) {
        // Explicit cleanup() is available to surface residue in a typed envelope.
        // Never guess ownership or remove a replacement tree on destructor failure.
    }
}
fs::path OwnedOutput::file_path(std::string_view logical) const {
    if (published_) throw Error("invalid_arguments","Output already published");
    auto path=staging_ / path_from_utf8(normalize_logical_path(logical));
    no_reparse(path.parent_path());
    if (exists_any(path)) fail("output_exists","Staged output already exists",path,0);
    return path;
}
void OwnedOutput::publish() {
    if (published_) throw Error("invalid_arguments","Output already published");
    no_reparse(staging_);
    const auto info=identity(staging_);
    if (file_id(info) != staging_id_ || info.dwVolumeSerialNumber != staging_volume_)
        fail("unsafe_path","Staging identity changed",staging_,0);
    if (exists_any(destination_)) fail("output_exists","Output appeared before publication",destination_,0);
    // No MOVEFILE_REPLACE_EXISTING, no cross-volume copy fallback.
    if (!MoveFileExW(api_path(staging_).c_str(),api_path(destination_).c_str(),MOVEFILE_WRITE_THROUGH)) {
        const auto error=GetLastError();
        if (exists_any(destination_)) fail("output_exists","Output won publication race",destination_,error);
        fail("io_error","Cannot publish staging directory",destination_,error);
    }
    published_=true;
}
void OwnedOutput::cleanup() {
    if (published_ || staging_.empty()) return;
    no_reparse(staging_);
    const auto info=identity(staging_);
    if (file_id(info) != staging_id_ || info.dwVolumeSerialNumber != staging_volume_)
        fail("unsafe_path","Refusing cleanup of replaced staging tree",staging_,0);
    std::error_code ec; fs::remove_all(api_path(staging_),ec);
    if (ec) fail("io_error","Owned staging cleanup left residue",staging_,static_cast<DWORD>(ec.value()));
    staging_.clear();
}
} // namespace bgs::scene
