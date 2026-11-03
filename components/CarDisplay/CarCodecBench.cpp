#include "CarCodecBench.hpp"
#include <string>
#include "CarPack.hpp"
#include "CarQoi565.hpp"
#include "CarDirtyRegion.hpp"
#include "esp_jpeg_dec.h"
#include "esp_heap_caps.h"
#include "esp_rom_crc.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <unistd.h>
#include <new>
#include <cerrno>
#define QOI_NO_STDIO
#define QOI_IMPLEMENTATION
#define QOI_MALLOC(n) heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
#define QOI_FREE(p) heap_caps_free(p)
#include "third_party/qoi.h"

namespace {
bool algorithm_checks() {
    uint16_t a[12]={}, b[12]={};
    if(!car_dirty_region(a,b,4,3).empty()) return false;
    b[0]=1;b[11]=65535;
    auto r=car_dirty_region(a,b,4,3);
    if(r.x1!=0||r.y1!=0||r.x2!=3||r.y2!=2)return false;
    b[0]=0;r=car_dirty_region(a,b,4,3);
    if(r.x1!=3||r.y1!=2||r.x2!=3||r.y2!=2)return false;
    uint8_t rgb[768];uint16_t out[256]{};
    for(unsigned i=0;i<256;++i){rgb[i*3]=i;rgb[i*3+1]=i^31;rgb[i*3+2]=255-i;}
    qoi_desc desc{16,16,3,0};int length=0;auto*q=(uint8_t*)qoi_encode(rgb,&desc,&length);
    bool ok=q && car_qoi565(q,length,out,16,16) && !car_qoi565(q,length-1,out,16,16) && !car_qoi565(q,length,out,17,16);
    if(ok) for(unsigned i=0;i<256;++i) if(out[i]!=uint16_t((rgb[i*3]>>3)<<11|(rgb[i*3+1]>>2)<<5|(rgb[i*3+2]>>3)))ok=false;
    heap_caps_free(q);
    uint16_t previous[256]; memcpy(previous, out, sizeof(out));
    memset(rgb,255,sizeof(rgb));q=(uint8_t*)qoi_encode(rgb,&desc,&length);
    CarDirtyBands bands;
    if(!q || !car_qoi565_diff(q,length,out,16,16,previous,bands))ok=false;
    if(ok)for(auto pixel:out)if(pixel!=65535)ok=false;
    const auto full = car_dirty_region(previous, out, 16, 16), fused = bands.finish().bounds;
    if (full.x1 != fused.x1 || full.x2 != fused.x2 || full.y1 != fused.y1 || full.y2 != fused.y2) ok = false;
    CarDirtyBands equal;
    if(q && (!car_qoi565_diff(q,length,out,16,16,out,equal) || equal.finish().count)) ok=false;
    heap_caps_free(q);return ok;
}
struct Stats {
    int64_t read[48] = {}, decode[48] = {}, total[48] = {};
    uint64_t bytes = 0;
    unsigned count = 0;
    void add(int64_t r, int64_t d, size_t n) { if(count < 48) { read[count]=r;decode[count]=d;total[count]=r+d;bytes+=n;++count; } }
    void print(const char *name) {
        int64_t r=0,d=0; for(unsigned i=0;i<count;++i){r+=read[i];d+=decode[i];}
        std::sort(total,total+count);
        ESP_LOGI("car_codec", "CODEC RESULT format=%s samples=%u bytes_mean=%llu read_us_mean=%llu decode_us_mean=%llu total_p95_us=%llu throughput_fps=%.3f",
            name,count,count?bytes/count:0,count?uint64_t(r/count):0,count?uint64_t(d/count):0,
            count?uint64_t(total[(count*95+99)/100-1]):0,count?count*1000000.0/(r+d):0);
    }
};
bool decode_jpeg(jpeg_dec_handle_t decoder, uint8_t *input, size_t length, uint8_t *output, size_t capacity, uint8_t *block) {
    jpeg_dec_io_t io{}; jpeg_dec_header_info_t info{};
    io.inbuf=input;io.inbuf_len=length;
    int bytes=0,count=0;
    if(jpeg_dec_parse_header(decoder,&io,&info)!=JPEG_ERR_OK || info.width!=448 || info.height!=368 ||
        jpeg_dec_get_outbuf_len(decoder,&bytes)!=JPEG_ERR_OK || bytes<=0 ||
        jpeg_dec_get_process_count(decoder,&count)!=JPEG_ERR_OK || count<=0) return false;
    if (block && bytes>448*16*2) return false;
    if (!block && size_t(bytes)>capacity) return false;
    io.outbuf=block?block:output;
    size_t offset=0;
    for(int i=0;i<count;++i) {
        if(jpeg_dec_process(decoder,&io)!=JPEG_ERR_OK || io.out_size<=0 || size_t(io.out_size)>capacity-offset) return false;
        if(block) { if(io.out_size>bytes) return false; std::memcpy(output+offset,block,io.out_size); }
        offset+=io.out_size;
    }
    return offset==448*368*2;
}
bool write_data(FILE *f, const uint8_t *data, size_t length, uint8_t *staging) {
    while(length) {
        size_t n=std::min(length,size_t(8192));std::memcpy(staging,data,n);
        if(fwrite(staging,1,n,f)!=n)return false;
        data+=n;length-=n;
    }
    return true;
}
bool write_sample(const char *path, const uint8_t *data, size_t length, uint8_t *staging) {
    FILE *f=fopen(path,"wb"); if(!f) return false;
    setvbuf(f,nullptr,_IONBF,0);
    bool ok=write_data(f,data,length,staging) && fflush(f)==0 && fsync(fileno(f))==0;
    return fclose(f)==0 && ok;
}
bool read_sample(const char *path, uint8_t *data, size_t length, uint8_t *staging) {
    FILE *f=fopen(path,"rb");if(!f)return false;
    setvbuf(f,nullptr,_IONBF,0);
    bool ok=true;
    while(length) {
        size_t n=std::min(length,size_t(8192));
        if(::read(fileno(f),staging,n)!=static_cast<ssize_t>(n)){ok=false;break;}
        std::memcpy(data,staging,n);data+=n;length-=n;
    }
    return fclose(f)==0 && ok;
}
}
void car_codec_bench(bool (*cancel)(void *), void *context, const char *directory) {
    const std::string qp = std::string(directory) + "/codec-diagnostic.qoi", rp = std::string(directory) + "/codec-diagnostic.rgb565";
    const char *qpath = qp.c_str(), *rpath = rp.c_str();
    constexpr size_t pixels=448*368, raw_bytes=pixels*2;
    std::atomic<bool> stop{false}; CarPack pack(directory);
    jpeg_dec_handle_t full=nullptr,blocks=nullptr;
    jpeg_dec_config_t cfg=DEFAULT_JPEG_DEC_CONFIG();cfg.output_type=JPEG_PIXEL_FORMAT_RGB565_LE;
    uint8_t *input=(uint8_t*)heap_caps_malloc(131072,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    uint8_t *reference=(uint8_t*)heap_caps_aligned_alloc(16,raw_bytes,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    uint8_t *output=(uint8_t*)heap_caps_aligned_alloc(16,raw_bytes,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    uint8_t *rgb=(uint8_t*)heap_caps_malloc(pixels*3,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    uint8_t *block=(uint8_t*)heap_caps_aligned_alloc(64,448*16*2,MALLOC_CAP_INTERNAL|MALLOC_CAP_DMA);
    auto *stats=static_cast<Stats *>(heap_caps_malloc(4*sizeof(Stats),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    if(stats) for(unsigned i=0;i<4;++i) new(stats+i) Stats();
    bool ok=input&&reference&&output&&rgb&&block&&stats&&algorithm_checks();
    if(ok) ok=pack.open(stop)==ESP_OK && pack.width()==448 && pack.height()==368 && jpeg_dec_open(&cfg,&full)==JPEG_ERR_OK;
    cfg.block_enable=true;
    if(ok) ok=jpeg_dec_open(&cfg,&blocks)==JPEG_ERR_OK;
    ESP_LOGI("car_codec","CODEC BEGIN views=16 repeats=3 rgb565_output=1 internal_free=%u psram_free=%u",(unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),(unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    for(unsigned view=0;ok && view<16 && !cancel(context);++view) {
        uint32_t index=view*pack.count()/16;size_t length=0;
        ok=pack.readFrame(index,input,131072,length)==ESP_OK && decode_jpeg(full,input,length,reference,raw_bytes,nullptr);
        if(!ok)break;
        for(size_t i=0;i<pixels;++i) {
            uint16_t v=((uint16_t*)reference)[i];
            rgb[i*3]=(v>>11)*255/31;rgb[i*3+1]=((v>>5)&63)*255/63;rgb[i*3+2]=(v&31)*255/31;
        }
        qoi_desc desc{448,368,3,0};int qbytes=0;
        auto *q=(uint8_t*)qoi_encode(rgb,&desc,&qbytes);
        ok=q && qbytes>0 && write_sample(qpath,q,qbytes,block) && write_sample(rpath,reference,raw_bytes,block);
        ESP_LOGI("car_codec","CODEC SAMPLE view=%lu jpeg=%u qoi=%d crc=%08lx internal_free=%u psram_free=%u",(unsigned long)index,(unsigned)length,qbytes,(unsigned long)esp_rom_crc32_le(0,reference,raw_bytes),(unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),(unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
        for(unsigned repeat=0;ok && repeat<3 && !cancel(context);++repeat) {
            // Rotate order to reduce systematic file-system cache bias.
            for(unsigned order=0;ok && order<4;++order) {
                unsigned mode=(order+repeat)%4;
                int64_t start=esp_timer_get_time(); size_t n=mode<2?length:mode==2?size_t(qbytes):raw_bytes;
                if(mode<2)ok=pack.readFrame(index,input,131072,length)==ESP_OK;
                else ok=read_sample(mode==2?qpath:rpath,mode==2?q:output,n,block);
                int64_t read=esp_timer_get_time()-start;start=esp_timer_get_time();
                if(ok && mode<2)ok=decode_jpeg(mode==0?full:blocks,input,length,output,raw_bytes,mode==1?block:nullptr);
                else if(ok && mode==2)ok=car_qoi565(q,qbytes,(uint16_t*)output,448,368);
                int64_t decode=esp_timer_get_time()-start;
                if(ok)ok=std::memcmp(output,reference,raw_bytes)==0;
                if(ok)stats[mode].add(read,decode,n);
                vTaskDelay(1);
            }
        }
        heap_caps_free(q);
    }
    if(stats) for(unsigned i=0;i<4;++i)stats[i].print(i==0?"JPEG_FULL":i==1?"JPEG_INTERNAL_BLOCK":i==2?"QOI565":"SD_RGB565");
    ESP_LOGI("car_codec","CODEC END status=%s equal_rgb565=%u",ok&&!cancel(context)&&stats&&stats[0].count==48?"complete":"cancelled_or_error",ok);
    if(full)jpeg_dec_close(full);
    if(blocks)jpeg_dec_close(blocks);
    heap_caps_free(input);heap_caps_free(reference);heap_caps_free(output);heap_caps_free(rgb);heap_caps_free(block);
    heap_caps_free(stats);
    remove(qpath);remove(rpath);
}

bool car_qoi_prepare(bool (*cancel)(void *), void *context, const char *directory) {
    struct Header {
        char magic[8];uint32_t version,count,width,height,total,table_crc,payload_crc,header_crc;uint8_t reserved[24];
    };
    struct Entry { uint32_t offset,size,crc,index; };
    static_assert(sizeof(Header)==64 && sizeof(Entry)==16);
    const std::string pp = std::string(directory) + "/frames.qoi.part", fp = std::string(directory) + "/frames.qoipack", bp = std::string(directory) + "/frames.qoi.previous";
    const char *part = pp.c_str(), *final = fp.c_str(), *previous = bp.c_str();
    std::atomic<bool> stop{false};CarPack source(directory);
    const esp_err_t source_result = source.open(stop);
    bool ok=source_result==ESP_OK && !source.qoi() && source.width()==448 && source.height()==368;
    if (!ok) ESP_LOGE("car_codec", "QOIPREP stage=source_open result=%s errno=%d", esp_err_to_name(source_result), errno);
    const char *stage="allocate";
    uint32_t attempted=UINT32_MAX, completed=0;
    constexpr size_t pixels=448*368, raw_bytes=pixels*2;
    auto *input=(uint8_t*)heap_caps_malloc(CarPack::QOI_MAX_FRAME_BYTES,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    auto *raw=(uint8_t*)heap_caps_aligned_alloc(16,raw_bytes,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    auto *verify=(uint8_t*)heap_caps_aligned_alloc(16,raw_bytes,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    auto *rgb=(uint8_t*)heap_caps_malloc(pixels*3,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    auto *table=(Entry*)heap_caps_calloc(source.count(),sizeof(Entry),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    auto *staging=(uint8_t*)heap_caps_aligned_alloc(64,8192,MALLOC_CAP_INTERNAL|MALLOC_CAP_DMA);
    jpeg_dec_handle_t decoder=nullptr;jpeg_dec_config_t cfg=DEFAULT_JPEG_DEC_CONFIG();cfg.output_type=JPEG_PIXEL_FORMAT_RGB565_LE;
    ok=ok&&input&&raw&&verify&&rgb&&table&&staging&&jpeg_dec_open(&cfg,&decoder)==JPEG_ERR_OK;
    Header header{};memcpy(header.magic,"CARPK02\0",8);header.version=2;
    header.count=source.count();header.width=448;header.height=368;
    uint32_t origin=source.sourceCrc();memcpy(header.reserved,&origin,sizeof(origin));
    header.total=64+header.count*sizeof(Entry);
    FILE *file=ok?fopen(part,"wb"):nullptr;ok=ok&&file;
    if(file)setvbuf(file,nullptr,_IONBF,0);
    if(ok)ok=fwrite(&header,1,64,file)==64&&fwrite(table,sizeof(Entry),header.count,file)==header.count;
    ESP_LOGI("car_codec","QOIPREP BEGIN frames=%lu original_header_crc=%08lx",(unsigned long)header.count,(unsigned long)origin);
    for(uint32_t i=0;ok&&i<header.count&&!cancel(context);++i) {
        attempted=i; stage="jpeg_read";
        size_t length=0;
        const esp_err_t read_result=source.readFrame(i,input,131072,length);
        ok=read_result==ESP_OK;
        if (!ok) ESP_LOGE("car_codec", "QOIPREP frame=%lu stage=jpeg_read result=%s errno=%d", (unsigned long)i, esp_err_to_name(read_result), errno);
        if (ok) {
            stage="jpeg_decode"; ok=decode_jpeg(decoder,input,length,raw,raw_bytes,nullptr);
            if (!ok) ESP_LOGE("car_codec", "QOIPREP frame=%lu stage=jpeg_decode jpeg_bytes=%u", (unsigned long)i, unsigned(length));
        }
        if(!ok)break;
        for(size_t p=0;p<pixels;++p) {
            uint16_t v=((uint16_t*)raw)[p];rgb[p*3]=(v>>11)*255/31;rgb[p*3+1]=((v>>5)&63)*255/63;rgb[p*3+2]=(v&31)*255/31;
        }
        stage="qoi_encode";
        qoi_desc desc{448,368,3,0};int length_q=0;auto*q=(uint8_t*)qoi_encode(rgb,&desc,&length_q);
        if (!q || length_q < 22 || length_q > CarPack::QOI_MAX_FRAME_BYTES) {
            ESP_LOGE("car_codec", "QOIPREP frame=%lu invalid_qoi_bytes=%d",
                     (unsigned long)i, length_q);
            ok = false;
        } else if (header.total + static_cast<uint32_t>(length_q) > CarPack::QOI_MAX_PACK_BYTES) {
            ESP_LOGE("car_codec", "QOIPREP frame=%lu pack_limit total=%lu next=%d",
                     (unsigned long)i, (unsigned long)header.total, length_q);
            ok = false;
        } else if (!car_qoi565(q, length_q, (uint16_t *)verify, 448, 368) ||
                   memcmp(verify, raw, raw_bytes)) {
            ESP_LOGE("car_codec", "QOIPREP frame=%lu RGB565 verification failed",
                     (unsigned long)i);
            ok = false;
        }
        if(ok) {
            stage="qoi_write";
            table[i]={header.total,(uint32_t)length_q,esp_rom_crc32_le(0,q,length_q),i};
            header.payload_crc=esp_rom_crc32_le(header.payload_crc,q,length_q);
            ok=write_data(file,q,length_q,staging);
            if (ok) { header.total+=length_q; ++completed; }
            else ESP_LOGE("car_codec", "QOIPREP frame=%lu stage=qoi_write offset=%lu bytes=%d position=%ld errno=%d ferror=%d",
                (unsigned long)i, (unsigned long)header.total, length_q, ftell(file), errno, ferror(file));
        }
        heap_caps_free(q);
        if(i%60==59)ESP_LOGI("car_codec","QOIPREP progress=%lu/%lu bytes=%lu",(unsigned long)(i+1),(unsigned long)header.count,(unsigned long)header.total);
        vTaskDelay(1);
    }
    ok=ok&&!cancel(context);
    if(ok) {
        stage="finalize";
        header.table_crc=esp_rom_crc32_le(0,(uint8_t*)table,header.count*sizeof(Entry));
        header.header_crc=esp_rom_crc32_le(0,(uint8_t*)&header,sizeof(header));
        ok=fseek(file,0,SEEK_SET)==0&&fwrite(&header,1,64,file)==64&&
            fwrite(table,sizeof(Entry),header.count,file)==header.count&&fflush(file)==0&&fsync(fileno(file))==0;
    }
    if(file && fclose(file)!=0)ok=false;
    if(decoder)jpeg_dec_close(decoder);
    source.close();
    heap_caps_free(staging);
    CarPack check;
    if(ok)stage="open_readback";
    if(ok)ok=check.open(stop,part)==ESP_OK&&check.qoi()&&check.originCrc()==origin;
    uint32_t payload_crc=0;
    for(uint32_t i=0;ok&&i<header.count&&!cancel(context);++i) {
        stage="readback"; attempted=i;
        size_t length=0;ok=check.readFrame(i,input,CarPack::QOI_MAX_FRAME_BYTES,length)==ESP_OK;
        if(ok)payload_crc=esp_rom_crc32_le(payload_crc,input,length);
        vTaskDelay(1);
    }
    check.close();
    ok=ok&&!cancel(context)&&payload_crc==header.payload_crc;
    if(ok) {
        FILE *old=fopen(final,"rb");bool exists=old!=nullptr;if(old)fclose(old);
        if(exists){remove(previous);ok=rename(final,previous)==0;}
        if(ok&&rename(part,final)!=0){if(exists)rename(previous,final);ok=false;}
    }
    if(!ok) ESP_LOGE("car_codec", "QOIPREP FAILURE stage=%s frame=%lu generated=%lu errno=%d cancelled=%u partial_retained=1 path=%s",
        stage, (unsigned long)attempted, (unsigned long)completed, errno, cancel(context), part);
    ESP_LOGI("car_codec","QOIPREP END status=%s frames=%lu bytes=%lu payload_crc=%08lx all_rgb565_equal=%u readback_verified=%u",
        ok?"complete":"cancelled_or_error",(unsigned long)header.count,(unsigned long)header.total,(unsigned long)payload_crc,ok,ok);
    heap_caps_free(input);heap_caps_free(raw);heap_caps_free(verify);heap_caps_free(rgb);heap_caps_free(table);
    return ok;
}

bool car_qoi_verify(bool (*cancel)(void *), void *context, const char *directory) {
    std::atomic<bool> stop{false}; CarPack jpeg(directory), qoi(directory);
    constexpr size_t raw_bytes = 448 * 368 * 2;
    auto *input = (uint8_t *)heap_caps_malloc(CarPack::QOI_MAX_FRAME_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    auto *expected = (uint16_t *)heap_caps_aligned_alloc(16, raw_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    auto *actual = (uint16_t *)heap_caps_aligned_alloc(16, raw_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    auto *previous = (uint16_t *)heap_caps_calloc(1, raw_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    jpeg_dec_handle_t decoder = nullptr;
    jpeg_dec_config_t cfg = DEFAULT_JPEG_DEC_CONFIG(); cfg.output_type = JPEG_PIXEL_FORMAT_RGB565_LE;
    bool ok = input && expected && actual && previous && algorithm_checks() &&
        jpeg.open(stop) == ESP_OK && qoi.openPreferred(stop) == ESP_OK && qoi.qoi() &&
        jpeg.width() == 448 && jpeg.height() == 368 && qoi.count() == jpeg.count() &&
        jpeg_dec_open(&cfg, &decoder) == JPEG_ERR_OK;
    unsigned verified = 0;
    ESP_LOGI("car_codec", "QOICHECK BEGIN frames=%lu readonly=1", (unsigned long)jpeg.count());
    for (unsigned i = 0; ok && i < jpeg.count() && !cancel(context); ++i) {
        size_t length = 0;
        ok = jpeg.readFrame(i, input, 131072, length) == ESP_OK &&
            decode_jpeg(decoder, input, length, (uint8_t *)expected, raw_bytes, nullptr) &&
            qoi.readFrame(i, input, CarPack::QOI_MAX_FRAME_BYTES, length) == ESP_OK;
        CarDirtyBands bands;
        if (ok) {
            const bool plain = car_qoi565(input, length, actual, 448, 368);
            const bool plain_equal = plain && !memcmp(expected, actual, raw_bytes);
            const bool compared = car_qoi565_diff(input, length, actual, 448, 368, previous, bands);
            const bool compared_equal = compared && !memcmp(expected, actual, raw_bytes);
            ok = plain_equal && compared_equal;
            if (!ok) ESP_LOGE("car_codec", "QOICHECK mismatch frame=%u plain=%d plain_equal=%d diff=%d diff_equal=%d",
                             i, plain, plain_equal, compared, compared_equal);
        }
        const auto plan = ok ? car_dirty_plan(previous, actual, 448, 368) : CarDirtyPlan{};
        const auto fused = bands.finish().bounds;
        if (ok) {
            ok = fused.x1 == plan.bounds.x1 && fused.x2 == plan.bounds.x2 &&
                 fused.y1 == plan.bounds.y1 && fused.y2 == plan.bounds.y2;
            if (!ok) ESP_LOGE("car_codec", "QOICHECK bounds frame=%u diff=%d,%d,%d,%d scan=%d,%d,%d,%d",
                i, fused.x1, fused.y1, fused.x2, fused.y2, plan.bounds.x1, plan.bounds.y1, plan.bounds.x2, plan.bounds.y2);
        }
        // Independent coverage oracle: every changed RGB565 pixel must be sent.
        for (unsigned p = 0; ok && p < raw_bytes / 2; ++p) if (previous[p] != expected[p]) {
            const int x = p % 448, y = p / 448;
            bool covered = false;
            for (unsigned r = 0; r < plan.count; ++r) {
                const auto &area = plan.regions[r];
                if (x >= area.x1 && x <= area.x2 && y >= area.y1 && y <= area.y2) { covered = true; break; }
            }
            if (!covered) { ESP_LOGE("car_codec", "QOICHECK uncovered frame=%u pixel=%u,%u", i, x, y); ok = false; }
        }
        if (ok) { memcpy(previous, expected, raw_bytes); ++verified; }
        if ((i + 1) % 60 == 0) ESP_LOGI("car_codec", "QOICHECK progress=%u/%lu", verified, (unsigned long)jpeg.count());
        vTaskDelay(1);
    }
    ok = ok && !cancel(context) && verified == jpeg.count();
    ESP_LOGI("car_codec", "QOICHECK END status=%s frames=%u equal_rgb565=%u dirty_coverage=%u readonly=1",
        ok ? "complete" : "cancelled_or_error", verified, ok, ok);
    if (decoder) jpeg_dec_close(decoder);
    heap_caps_free(input); heap_caps_free(expected); heap_caps_free(actual); heap_caps_free(previous);
    return ok;
}
