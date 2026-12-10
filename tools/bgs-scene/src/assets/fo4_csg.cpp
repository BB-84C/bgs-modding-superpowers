#include "bgs_scene/fo4_csg.hpp"
#include <algorithm>
#include <istream>
#include <limits>
#include <zlib.h>

namespace bgs::scene {
namespace {
constexpr uint64_t header_size=12, chunk_entry_size=8, object_entry_size=20;
constexpr uint32_t max_objects=65536, max_chunks=16384, max_packed_block=128*1024;
struct Chunk {uint32_t size,offset;};

uint32_t hash_name(std::string_view name) {
    if(name.size()<5||name.size()>255)throw Error("invalid_arguments","Expected an ASCII CSG filename");
    std::string folded;folded.reserve(name.size());
    for(unsigned char c:name){
        if(c<32||c>126||c=='/'||c=='\\'||c==':')throw Error("invalid_arguments","Expected a plain ASCII CSG filename");
        folded.push_back(static_cast<char>(c>='A'&&c<='Z'?c+32:c));
    }
    if(!folded.ends_with(".csg"))throw Error("invalid_arguments","Expected .csg input");
    uint32_t digest=0; // Bethesda reflected CRC-32, init/xorout both zero.
    for(unsigned char c:std::string_view(folded).substr(0,folded.size()-4)){
        digest^=c;
        for(unsigned bit=0;bit<8;++bit)digest=(digest>>1)^((digest&1)?0xedb88320u:0u);
    }
    return digest;
}
void exact_read(std::istream& in,uint64_t offset,std::span<uint8_t> out){
    in.seekg(static_cast<std::streamoff>(offset),std::ios::beg);
    if(!in)throw Error("io_error","Could not seek to CSG byte range",Json::Object{{"file_offset",offset}});
    in.read(reinterpret_cast<char*>(out.data()),static_cast<std::streamsize>(out.size()));
    if(!in||in.gcount()!=static_cast<std::streamsize>(out.size()))
        throw Error("malformed_input","Truncated CSG byte range",Json::Object{{"file_offset",offset},{"requested_bytes",out.size()}});
}
}
Fo4CsgRange read_fo4_csg_range(std::istream& in,std::string_view basename,uint32_t expected_hash,
                              uint64_t psg_offset,uint64_t length){
    if(!length)throw Error("invalid_arguments","CSG length must be positive");
    if(length>fo4_csg_max_range)throw Error("resource_limit","CSG range exceeds 1 MiB");
    const auto hash=hash_name(basename);
    if(hash!=expected_hash)throw Error("hash_mismatch","Filename stem does not match expected BSCRC32",Json::Object{{"observed",hash},{"expected",expected_hash}});
    in.seekg(0,std::ios::end);const auto file_end=in.tellg();
    if(!in||file_end==std::streampos(-1))throw Error("io_error","CSG input is not a readable seekable stream");
    const auto size=static_cast<uint64_t>(file_end);
    if(size<header_size)throw Error("malformed_input","Truncated CSG header");
    if(size>std::numeric_limits<uint32_t>::max())throw Error("resource_limit","CSG file exceeds 32-bit directory profile");
    std::vector<uint8_t> directory(header_size);exact_read(in,0,directory);
    Reader header(directory,"CSG header");
    if(header.string(4)!="bcsg")throw Error("unsupported_format","Expected FO4 bcsg container");
    const auto objects=header.u32(),chunks=header.u32();
    if(!chunks)throw Error("malformed_input","CSG chunk table is empty");
    if(chunks>max_chunks||objects>max_objects)throw Error("resource_limit","CSG directory exceeds entry budget");
    const uint64_t table_bytes=uint64_t(chunks)*chunk_entry_size, object_bytes=uint64_t(objects)*object_entry_size;
    uint64_t cursor=header_size+table_bytes+object_bytes;
    if(cursor>=size)throw Error("malformed_input","Truncated CSG directories or payload");
    directory.resize(static_cast<size_t>(header_size+table_bytes));
    exact_read(in,header_size,std::span(directory).subspan(header_size));
    Reader table(std::span<const uint8_t>(directory).subspan(header_size),"CSG chunk directory");
    std::vector<Chunk> rows;rows.reserve(chunks);
    for(uint32_t i=0;i<chunks;++i){
        const Chunk row{table.u32(),table.u32()};
        if(row.size>max_packed_block)throw Error("resource_limit","CSG compressed block exceeds 128 KiB",Json::Object{{"block",i}});
        if(!row.size||row.offset!=cursor||row.size>size-cursor)
            throw Error("malformed_input","CSG block ranges are not contiguous within the file",Json::Object{{"block",i}});
        cursor+=row.size;rows.push_back(row);
    }
    if(cursor!=size)throw Error("malformed_input","CSG final range does not end at EOF");
    const auto upper=uint64_t(chunks)*fo4_csg_block_bytes;
    // Check with subtraction, before computing a potentially overflowing end.
    if(psg_offset>=upper||length>upper-psg_offset)
        throw Error("range_out_of_bounds","Requested PSG range exceeds directory coverage");
    const auto end=psg_offset+length;
    Fo4CsgRange out;
    out.file_bytes=size;out.psg_offset=psg_offset;out.filename_hash=hash;out.chunk_count=chunks;out.object_count=objects;
    out.directory_bytes_read=directory.size();out.object_directory_bytes_skipped=object_bytes;out.directory_sha256=sha256(directory);
    out.bytes.reserve(static_cast<size_t>(length));
    std::vector<uint8_t> inflated(fo4_csg_block_bytes+1);
    for(auto i=static_cast<uint32_t>(psg_offset/fo4_csg_block_bytes);i<=(end-1)/fo4_csg_block_bytes;++i){
        const auto row=rows[i];std::vector<uint8_t> packed(row.size);exact_read(in,row.offset,packed);
        uLong packed_used=row.size;uLongf len=static_cast<uLongf>(inflated.size());
        // Bounded input/output; uncompress2 returns consumed bytes at stream end.
        const auto status=uncompress2(inflated.data(),&len,packed.data(),&packed_used);
        if(status!=Z_OK||packed_used!=row.size||!len||len>fo4_csg_block_bytes||(i+1<chunks&&len!=fo4_csg_block_bytes))
            throw Error("bad_compression","CSG chunk is incomplete, overlong, has trailing data or wrong inflation size",Json::Object{{"block",i},{"zlib_status",status}});
        const auto start=uint64_t(i)*fo4_csg_block_bytes;
        const auto lo=std::max(start,psg_offset)-start,hi=std::min(start+fo4_csg_block_bytes,end)-start;
        if(hi>len)throw Error("range_out_of_bounds","Requested PSG range exceeds the final short chunk",Json::Object{{"block",i},{"inflated_bytes",len}});
        out.bytes.insert(out.bytes.end(),inflated.begin()+static_cast<ptrdiff_t>(lo),inflated.begin()+static_cast<ptrdiff_t>(hi));
        out.packed_bytes_read+=row.size;out.inflated_bytes+=len;
        out.blocks.push_back({i,row.size,static_cast<uint32_t>(len),row.offset,start,sha256(packed),sha256(std::span(inflated).first(len))});
    }
    return out;
}
}
