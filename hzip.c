#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <windows.h>

// 常量定义 
#define MAX_SYMBOLS      257     // 0-255 + EOF(256)
#define BUFFER_SIZE      4096
#define MAX_PATH_LEN     260

typedef struct {
    unsigned char len;
} code_length_t;

typedef struct node {
    int symbol;
    long long freq;
    struct node *left, *right;
} node_t;

typedef struct {
    unsigned int code;
    unsigned char len;
} canonical_code_t;

static long long freq_table[MAX_SYMBOLS] = {0};

//辅助函数: 确保目录存在
static void ensure_directory(const char *path) {
    char tmp[MAX_PATH_LEN];
    char *p = NULL;
    size_t len;
    snprintf(tmp, sizeof(tmp), "%s", path);
    len = strlen(tmp);
    if (tmp[len-1] == '\\') tmp[len-1] = '\0';
    for(p = tmp + 1; *p; p++) {
        if(*p == '\\') {
            *p = '\0';
            CreateDirectory(tmp, NULL);
            *p = '\\';
        }
    }
    CreateDirectory(tmp, NULL);
}

// 提取文件名中的基本名称 (去掉路径) 
static const char* get_basename(const char *path) {
    const char *p = strrchr(path, '\\');
    if (p) return p + 1;
    p = strrchr(path, '/');
    if (p) return p + 1;
    return path;
}

// 统计文件频率 
static int count_file_frequencies(const char *filename) {
    FILE *fp = fopen(filename, "rb");
    if (!fp) return 0;
    unsigned char buffer[BUFFER_SIZE];
    size_t bytes;
    while ((bytes = fread(buffer, 1, BUFFER_SIZE, fp)) > 0) {
        for (size_t i = 0; i < bytes; i++) {
            freq_table[buffer[i]]++;
        }
    }
    fclose(fp);
    return 1;
}

// 构建 Huffman 树 
static int compare_nodes(const void *a, const void *b) {
    node_t *na = *(node_t**)a;
    node_t *nb = *(node_t**)b;
    if (na->freq < nb->freq) return -1;
    if (na->freq > nb->freq) return 1;
    return 0;
}

static void generate_code_lengths(node_t *root, int depth, code_length_t *lengths) {
    if (!root) return;
    if (root->symbol >= 0) {
        lengths[root->symbol].len = (unsigned char)depth;
        return;
    }
    generate_code_lengths(root->left, depth + 1, lengths);
    generate_code_lengths(root->right, depth + 1, lengths);
}

static node_t* build_huffman_tree(code_length_t *lengths) {
    node_t **nodes = malloc(MAX_SYMBOLS * sizeof(node_t*));
    int node_count = 0;
    for (int i = 0; i < MAX_SYMBOLS; i++) {
        if (freq_table[i] > 0) {
            nodes[node_count] = malloc(sizeof(node_t));
            nodes[node_count]->symbol = i;
            nodes[node_count]->freq = freq_table[i];
            nodes[node_count]->left = nodes[node_count]->right = NULL;
            node_count++;
        }
    }
    if (node_count == 0) {
        free(nodes);
        return NULL;
    }
    if (node_count == 1) {
        node_t *dummy = malloc(sizeof(node_t));
        dummy->symbol = -1;
        dummy->freq = 0;
        dummy->left = dummy->right = NULL;
        nodes[node_count++] = dummy;
    }

    while (node_count > 1) {
        qsort(nodes, node_count, sizeof(node_t*), compare_nodes);
        node_t *left = nodes[0];
        node_t *right = nodes[1];
        node_t *parent = malloc(sizeof(node_t));
        parent->symbol = -1;
        parent->freq = left->freq + right->freq;
        parent->left = left;
        parent->right = right;
        nodes[0] = parent;
        for (int i = 1; i < node_count - 1; i++) nodes[i] = nodes[i+1];
        node_count--;
    }
    node_t *root = nodes[0];
    free(nodes);
    generate_code_lengths(root, 0, lengths);
    return root;
}

static void free_huffman_tree(node_t *root) {
    if (!root) return;
    free_huffman_tree(root->left);
    free_huffman_tree(root->right);
    free(root);
}

// Canonical Huffman 码字生成 
static void generate_canonical_codes(code_length_t *lengths, canonical_code_t *codes) {
    int max_len = 0;
    for (int i = 0; i < MAX_SYMBOLS; i++) {
        if (lengths[i].len > max_len) max_len = lengths[i].len;
    }
    int *bl_count = calloc(max_len + 1, sizeof(int));
    for (int i = 0; i < MAX_SYMBOLS; i++) {
        if (lengths[i].len > 0) bl_count[lengths[i].len]++;
    }
    unsigned int *next_code = malloc((max_len + 1) * sizeof(unsigned int));
    unsigned int code = 0;
    for (int len = 1; len <= max_len; len++) {
        code = (code + bl_count[len-1]) << 1;
        next_code[len] = code;
    }
    for (int sym = 0; sym < MAX_SYMBOLS; sym++) {
        unsigned char len = lengths[sym].len;
        if (len == 0) {
            codes[sym].code = 0;
            codes[sym].len = 0;
        } else {
            codes[sym].code = next_code[len];
            codes[sym].len = len;
            next_code[len]++;
        }
    }
    free(bl_count);
    free(next_code);
}

// 读写码长表 
static int write_code_lengths(FILE *out, code_length_t *lengths) {
    for (int i = 0; i < MAX_SYMBOLS; i++) {
        fputc(lengths[i].len, out);
    }
    return 1;
}

static int read_code_lengths(FILE *in, code_length_t *lengths) {
    for (int i = 0; i < MAX_SYMBOLS; i++) {
        int c = fgetc(in);
        if (c == EOF) return 0;
        lengths[i].len = (unsigned char)c;
    }
    return 1;
}

//. 压缩/解压核心函数 
static size_t compress_data(const unsigned char *input, size_t input_len,
                            unsigned char **output, canonical_code_t *codes) {
    size_t max_out = input_len * 16 + 16;
    unsigned char *out_buf = malloc(max_out);
    if (!out_buf) return 0;
    size_t out_pos = 0;
    unsigned long long bit_buffer = 0;
    int bits_in_buffer = 0;

    for (size_t i = 0; i < input_len; i++) {
        unsigned char sym = input[i];
        unsigned int code = codes[sym].code;
        unsigned char len = codes[sym].len;
        for (int b = len-1; b >= 0; b--) {
            bit_buffer = (bit_buffer << 1) | ((code >> b) & 1);
            bits_in_buffer++;
            if (bits_in_buffer == 8) {
                out_buf[out_pos++] = (unsigned char)bit_buffer;
                bit_buffer = 0;
                bits_in_buffer = 0;
            }
        }
    }
    unsigned int eof_code = codes[256].code;
    unsigned char eof_len = codes[256].len;
    for (int b = eof_len-1; b >= 0; b--) {
        bit_buffer = (bit_buffer << 1) | ((eof_code >> b) & 1);
        bits_in_buffer++;
        if (bits_in_buffer == 8) {
            out_buf[out_pos++] = (unsigned char)bit_buffer;
            bit_buffer = 0;
            bits_in_buffer = 0;
        }
    }
    if (bits_in_buffer > 0) {
        bit_buffer <<= (8 - bits_in_buffer);
        out_buf[out_pos++] = (unsigned char)bit_buffer;
    }
    *output = out_buf;
    return out_pos;
}

static size_t decompress_data(const unsigned char *input, size_t input_len,
                              unsigned char **output, code_length_t *lengths) {
    canonical_code_t codes[MAX_SYMBOLS];
    generate_canonical_codes(lengths, codes);
    typedef struct {
        unsigned int code;
        unsigned char len;
        int sym;
    } decode_entry;
    decode_entry *table = malloc(MAX_SYMBOLS * sizeof(decode_entry));
    int entry_cnt = 0;
    for (int sym = 0; sym < MAX_SYMBOLS; sym++) {
        if (lengths[sym].len > 0) {
            table[entry_cnt].code = codes[sym].code;
            table[entry_cnt].len = lengths[sym].len;
            table[entry_cnt].sym = sym;
            entry_cnt++;
        }
    }
    for (int i = 0; i < entry_cnt-1; i++) {
        for (int j = i+1; j < entry_cnt; j++) {
            if (table[i].len > table[j].len ||
               (table[i].len == table[j].len && table[i].code > table[j].code)) {
                decode_entry tmp = table[i];
                table[i] = table[j];
                table[j] = tmp;
            }
        }
    }
    size_t out_capacity = input_len * 2;
    unsigned char *out_buf = malloc(out_capacity);
    if (!out_buf) { free(table); return 0; }
    size_t out_len = 0;
    unsigned long long bit_buffer = 0;
    int bits_in_buffer = 0;
    size_t in_pos = 0;
    unsigned char current_byte = 0;

    while (in_pos < input_len) {
        while (bits_in_buffer < 16 && in_pos < input_len) {
            current_byte = input[in_pos++];
            bit_buffer = (bit_buffer << 8) | current_byte;
            bits_in_buffer += 8;
        }
        int matched = -1;
        for (int i = 0; i < entry_cnt; i++) {
            unsigned char len = table[i].len;
            if (len > bits_in_buffer) break;
            unsigned int code = (unsigned int)(bit_buffer >> (bits_in_buffer - len));
            if (code == table[i].code) {
                matched = table[i].sym;
                bits_in_buffer -= len;
                bit_buffer &= ((1ULL << bits_in_buffer) - 1);
                break;
            }
        }
        if (matched == -1) {
            free(table); free(out_buf);
            return 0;
        }
        if (matched == 256) break;
        if (out_len >= out_capacity) {
            out_capacity *= 2;
            unsigned char *new_buf = realloc(out_buf, out_capacity);
            if (!new_buf) { free(table); free(out_buf); return 0; }
            out_buf = new_buf;
        }
        out_buf[out_len++] = (unsigned char)matched;
    }
    free(table);
    *output = out_buf;
    return out_len;
}

// 多文件打包格式 
#define MAGIC "HUFF"
#define VERSION 1

// 压缩文件列表 (每个文件的存储名已由调用者确定) 
static int compress_files(const char **file_names, int file_count, const char *output_file) {
    FILE *out = fopen(output_file, "wb");
    if (!out) {
        printf("无法创建输出文件: %s\n", output_file);
        return 0;
    }
    fwrite(MAGIC, 1, 4, out);
    fputc(VERSION, out);
    fwrite(&file_count, 4, 1, out);

    LARGE_INTEGER start, end, freq;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&start);

    long long total_raw = 0, total_compressed = 0;

    for (int i = 0; i < file_count; i++) {
        const char *fname = file_names[i];
        printf("压缩: %s\n", fname);

        FILE *fp = fopen(fname, "rb");
        if (!fp) {
            printf("  警告: 无法打开文件，跳过\n");
            continue;
        }
        fseek(fp, 0, SEEK_END);
        long long raw_size = ftell(fp);
        fseek(fp, 0, SEEK_SET);
        unsigned char *raw_data = malloc(raw_size);
        if (!raw_data) { fclose(fp); continue; }
        fread(raw_data, 1, raw_size, fp);
        fclose(fp);

        memset(freq_table, 0, sizeof(freq_table));
        for (long long j = 0; j < raw_size; j++) freq_table[raw_data[j]]++;
        freq_table[256] = 1;

        code_length_t lengths[MAX_SYMBOLS] = {0};
        node_t *tree = build_huffman_tree(lengths);
        if (!tree) {
            free(raw_data);
            continue;
        }
        free_huffman_tree(tree);

        canonical_code_t codes[MAX_SYMBOLS] = {0};
        generate_canonical_codes(lengths, codes);

        unsigned char *compressed_data = NULL;
        size_t compressed_size = compress_data(raw_data, raw_size, &compressed_data, codes);
        if (!compressed_data) {
            free(raw_data);
            continue;
        }

        unsigned short name_len = strlen(fname);
        fwrite(&name_len, 2, 1, out);
        fwrite(fname, 1, name_len, out);
        fwrite(&raw_size, 8, 1, out);
        fwrite(&compressed_size, 8, 1, out);
        write_code_lengths(out, lengths);
        fwrite(compressed_data, 1, compressed_size, out);

        total_raw += raw_size;
        total_compressed += compressed_size;

        free(raw_data);
        free(compressed_data);
    }

    QueryPerformanceCounter(&end);
    double elapsed = (double)(end.QuadPart - start.QuadPart) / freq.QuadPart;
    fclose(out);

    printf("\n压缩完成!\n");
    printf("原始总大小: %lld 字节\n", total_raw);
    printf("压缩后大小: %lld 字节\n", total_compressed);
    printf("压缩比: %.2f%% (压缩后/原始)\n", (double)total_compressed / total_raw * 100);
    printf("压缩用时: %.3f 秒\n", elapsed);
    return 1;
}

// 解压文件 - 修改后不显示原文件和压缩后大小 
static int decompress_file(const char *archive_file, const char *output_dir) {
    FILE *in = fopen(archive_file, "rb");
    if (!in) {
        printf("无法打开压缩文件: %s\n", archive_file);
        return 0;
    }
    char magic[5] = {0};
    fread(magic, 1, 4, in);
    if (strcmp(magic, MAGIC) != 0) {
        printf("无效的压缩文件格式\n");
        fclose(in);
        return 0;
    }
    int ver = fgetc(in);
    if (ver != VERSION) {
        printf("不支持的压缩文件版本\n");
        fclose(in);
        return 0;
    }
    int file_count = 0;
    fread(&file_count, 4, 1, in);

    LARGE_INTEGER start, end, freq;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&start);

    // 不再统计原始总大小和压缩后总大小（但仍需读取以跳过数据，但不输出）
    for (int i = 0; i < file_count; i++) {
        unsigned short name_len;
        fread(&name_len, 2, 1, in);
        char *fname = malloc(name_len + 1);
        fread(fname, 1, name_len, in);
        fname[name_len] = '\0';
        long long raw_size, comp_size;
        fread(&raw_size, 8, 1, in);
        fread(&comp_size, 8, 1, in);

        code_length_t lengths[MAX_SYMBOLS] = {0};
        if (!read_code_lengths(in, lengths)) {
            printf("读取码表失败\n");
            free(fname);
            fclose(in);
            return 0;
        }

        unsigned char *comp_data = malloc(comp_size);
        fread(comp_data, 1, comp_size, in);

        unsigned char *raw_data = NULL;
        size_t dec_size = decompress_data(comp_data, comp_size, &raw_data, lengths);
        if (dec_size != (size_t)raw_size) {
            printf("警告: 解压大小与原始大小不符 (%zu vs %lld)\n", dec_size, raw_size);
        }

        char out_path[MAX_PATH_LEN];
        if (output_dir) {
            snprintf(out_path, sizeof(out_path), "%s\\%s", output_dir, fname);
        } else {
            snprintf(out_path, sizeof(out_path), "%s", fname);
        }
        char dir_part[MAX_PATH_LEN];
        strcpy(dir_part, out_path);
        char *last_slash = strrchr(dir_part, '\\');
        if (last_slash) {
            *last_slash = '\0';
            ensure_directory(dir_part);
        }
        FILE *out_fp = fopen(out_path, "wb");
        if (out_fp) {
            fwrite(raw_data, 1, dec_size, out_fp);
            fclose(out_fp);
            printf("解压: %s -> %s\n", fname, out_path);
        } else {
            printf("无法写入文件: %s\n", out_path);
        }
        free(fname);
        free(comp_data);
        free(raw_data);
    }
    fclose(in);

    QueryPerformanceCounter(&end);
    double elapsed = (double)(end.QuadPart - start.QuadPart) / freq.QuadPart;
    printf("\n解压完成!\n");
    printf("解压用时: %.3f 秒\n", elapsed);
    return 1;
}

//目录与通配符处理
//递归收集目录下所有文件的相对路径
static void collect_files_from_dir(const char *dir, const char *base, char ***file_list, int *count) {
    char search_path[MAX_PATH_LEN];
    snprintf(search_path, sizeof(search_path), "%s\\*", dir);
    WIN32_FIND_DATA fd;
    HANDLE hFind = FindFirstFile(search_path, &fd);
    if (hFind == INVALID_HANDLE_VALUE) return;
    do {
        if (strcmp(fd.cFileName, ".") == 0 || strcmp(fd.cFileName, "..") == 0) continue;
        char full_path[MAX_PATH_LEN];
        snprintf(full_path, sizeof(full_path), "%s\\%s", dir, fd.cFileName);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            collect_files_from_dir(full_path, base, file_list, count);
        } else {
            const char *rel = full_path + strlen(base) + 1;  // 去掉基础目录和反斜杠
            *file_list = realloc(*file_list, (*count + 1) * sizeof(char*));
            (*file_list)[*count] = _strdup(rel);
            (*count)++;
        }
    } while (FindNextFile(hFind, &fd));
    FindClose(hFind);
}

//展开通配符模式 (如 *.txt) 返回匹配的文件名列表 (绝对或相对路径) 
static char** expand_wildcards(const char *pattern, int *count) {
    *count = 0;
    char **list = NULL;
    char dir_part[MAX_PATH_LEN];
    char file_part[MAX_PATH_LEN];
    char full_pattern[MAX_PATH_LEN];
    GetFullPathName(pattern, MAX_PATH_LEN, full_pattern, NULL);
    char *last_slash = strrchr(full_pattern, '\\');
    if (last_slash) {
        strcpy(dir_part, full_pattern);
        dir_part[last_slash - full_pattern] = '\0';
        strcpy(file_part, last_slash + 1);
    } else {
        strcpy(dir_part, ".");
        strcpy(file_part, full_pattern);
    }

    WIN32_FIND_DATA fd;
    char search_path[MAX_PATH_LEN];
    snprintf(search_path, sizeof(search_path), "%s\\*", dir_part);
    HANDLE hFind = FindFirstFile(search_path, &fd);
    if (hFind == INVALID_HANDLE_VALUE) return NULL;

    do {
        if (strcmp(fd.cFileName, ".") == 0 || strcmp(fd.cFileName, "..") == 0) continue;
        const char *fname = fd.cFileName;
        const char *pat = file_part;
        int match = 1;
        while (*pat && *fname) {
            if (*pat == '*') {
                pat++;
                if (!*pat) break;
                while (*fname && *fname != *pat) fname++;
                continue;
            } else if (*pat == '?') {
                pat++; fname++;
            } else if (*pat == *fname) {
                pat++; fname++;
            } else {
                match = 0;
                break;
            }
        }
        if (match && ((!*pat && !*fname) || (*pat == '*' && !pat[1]))) {
            char full_path[MAX_PATH_LEN];
            snprintf(full_path, sizeof(full_path), "%s\\%s", dir_part, fd.cFileName);
            list = realloc(list, (*count + 1) * sizeof(char*));
            list[*count] = _strdup(full_path);
            (*count)++;
        }
    } while (FindNextFile(hFind, &fd));
    FindClose(hFind);
    return list;
}

// 主程序与新命令解析 
void print_usage() {
    printf("=== 霍夫曼压缩工具 ===\n");
    printf("用法：hzip [选项] <参数>\n");
    printf("选项：\n");
    printf("  c <输入文件> <输出文件>              压缩单文件\n");
    printf("  c m <输出文件> <文件1> <文件2>...    压缩多文件（支持通配符 *.txt）\n");
    printf("  c d <目录> <输出文件>                压缩整个目录（含子目录）\n");
    printf("  x <压缩文件> [输出目录]              解压文件\n");
    printf("  h                                   显示帮助\n");
}

int main(int argc, char *argv[]) {
    if (argc < 2) {
        print_usage();
        return 1;
    }
    if (strcmp(argv[1], "h") == 0 || strcmp(argv[1], "help") == 0) {
        print_usage();
        return 0;
    }
    if (strcmp(argv[1], "x") == 0) {
        // 解压模式
        if (argc < 3) {
            print_usage();
            return 1;
        }
        const char *archive = argv[2];
        const char *outdir = (argc >= 4) ? argv[3] : ".";
        if (outdir) ensure_directory(outdir);
        decompress_file(archive, outdir);
        return 0;
    }
    if (strcmp(argv[1], "c") == 0) {
        if (argc < 4) {
            print_usage();
            return 1;
        }
        // 判断子模式
        if (strcmp(argv[2], "m") == 0) {
            // 多文件模式: hzip c m <输出.huf> <文件1> <文件2>...
            if (argc < 5) {
                print_usage();
                return 1;
            }
            const char *out_file = argv[3];
            char **files = NULL;
            int file_cnt = 0;
            // 收集所有输入文件 (支持通配符)
            for (int i = 4; i < argc; i++) {
                const char *pattern = argv[i];
                if (strchr(pattern, '*') || strchr(pattern, '?')) {
                    int cnt;
                    char **list = expand_wildcards(pattern, &cnt);
                    for (int j = 0; j < cnt; j++) {
                        files = realloc(files, (file_cnt + 1) * sizeof(char*));
                        // 存储时不包含路径，只取文件名
                        files[file_cnt++] = _strdup(get_basename(list[j]));
                        free(list[j]);
                    }
                    free(list);
                } else {
                    files = realloc(files, (file_cnt + 1) * sizeof(char*));
                    files[file_cnt++] = _strdup(get_basename(pattern));
                }
            }
            if (file_cnt == 0) {
                printf("没有找到任何文件。\n");
                return 1;
            }
            printf("找到 %d 个文件待压缩。\n", file_cnt);
            compress_files((const char**)files, file_cnt, out_file);
            for (int i = 0; i < file_cnt; i++) free(files[i]);
            free(files);
        } else if (strcmp(argv[2], "d") == 0) {
            // 目录模式: hzip c d <目录> <输出.huf>
            if (argc < 5) {
                print_usage();
                return 1;
            }
            const char *dir = argv[3];
            const char *out_file = argv[4];
            DWORD attr = GetFileAttributes(dir);
            if (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY)) {
                printf("错误: %s 不是有效目录\n", dir);
                return 1;
            }
            char abs_dir[MAX_PATH_LEN];
            GetFullPathName(dir, MAX_PATH_LEN, abs_dir, NULL);
            char **files = NULL;
            int file_cnt = 0;
            collect_files_from_dir(abs_dir, abs_dir, &files, &file_cnt);
            if (file_cnt == 0) {
                printf("目录中没有找到任何文件。\n");
                return 1;
            }
            printf("找到 %d 个文件待压缩 (保持目录结构)。\n", file_cnt);
            compress_files((const char**)files, file_cnt, out_file);
            for (int i = 0; i < file_cnt; i++) free(files[i]);
            free(files);
        } else {
            // 单文件模式: hzip c <输入文件> <输出.huf>
            const char *in_file = argv[2];
            const char *out_file = argv[3];
            // 检查输入文件是否存在
            if (GetFileAttributes(in_file) == INVALID_FILE_ATTRIBUTES) {
                printf("错误: 文件 %s 不存在\n", in_file);
                return 1;
            }
            const char *store_name = get_basename(in_file);
            // 单文件压缩实现
            FILE *out = fopen(out_file, "wb");
            if (!out) { printf("无法创建输出文件\n"); return 1; }
            fwrite(MAGIC, 1, 4, out);
            fputc(VERSION, out);
            int file_count = 1;
            fwrite(&file_count, 4, 1, out);

            LARGE_INTEGER start, end, freq;
            QueryPerformanceFrequency(&freq);
            QueryPerformanceCounter(&start);

            // 读取原始文件
            FILE *fp = fopen(in_file, "rb");
            if (!fp) { fclose(out); printf("无法打开输入文件\n"); return 1; }
            fseek(fp, 0, SEEK_END);
            long long raw_size = ftell(fp);
            fseek(fp, 0, SEEK_SET);
            unsigned char *raw_data = malloc(raw_size);
            if (!raw_data) { fclose(fp); fclose(out); return 1; }
            fread(raw_data, 1, raw_size, fp);
            fclose(fp);

            memset(freq_table, 0, sizeof(freq_table));
            for (long long j = 0; j < raw_size; j++) freq_table[raw_data[j]]++;
            freq_table[256] = 1;

            code_length_t lengths[MAX_SYMBOLS] = {0};
            node_t *tree = build_huffman_tree(lengths);
            if (!tree) { free(raw_data); fclose(out); return 1; }
            free_huffman_tree(tree);

            canonical_code_t codes[MAX_SYMBOLS] = {0};
            generate_canonical_codes(lengths, codes);

            unsigned char *compressed_data = NULL;
            size_t compressed_size = compress_data(raw_data, raw_size, &compressed_data, codes);
            if (!compressed_data) { free(raw_data); fclose(out); return 1; }

            unsigned short name_len = strlen(store_name);
            fwrite(&name_len, 2, 1, out);
            fwrite(store_name, 1, name_len, out);
            fwrite(&raw_size, 8, 1, out);
            fwrite(&compressed_size, 8, 1, out);
            write_code_lengths(out, lengths);
            fwrite(compressed_data, 1, compressed_size, out);

            QueryPerformanceCounter(&end);
            double elapsed = (double)(end.QuadPart - start.QuadPart) / freq.QuadPart;
            fclose(out);
            free(raw_data);
            free(compressed_data);

            printf("\n压缩完成!\n");
            printf("原始大小: %lld 字节\n", raw_size);
            printf("压缩后大小: %lld 字节\n", compressed_size);
            printf("压缩比: %.2f%%\n", (double)compressed_size / raw_size * 100);
            printf("压缩用时: %.3f 秒\n", elapsed);
        }
        return 0;
    }
    print_usage();
    return 1;
}
