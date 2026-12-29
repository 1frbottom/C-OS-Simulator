#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// 4KB Unix-Style Inode Filesystem Reader
// - Traverses Direct Blocks (3) and Single Indirect Block pointer table (0xFF-terminated) to reconstruct file contents

#ifdef _WIN32
#include <io.h>
#include <fcntl.h>
#endif

static FILE* openInputStream(int argc, char* argv[])
{
    if (argc == 2)
    {
        FILE* fp = fopen(argv[1], "rb");
        if (fp == NULL)
        {
            fprintf(stderr, "ERROR : fopen failed (%s)\n", argv[1]);
            exit(1);
        }
        return fp;
    }
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
#endif
    return stdin;
}

#define MAX_FILES 16
#define MAX_BLOCKS 208
#define BLOCK_SIZE 16
#define MAX_FILENAME_LEN 24
#define MAX_FILE_BLOCKS 3

#define FILESYSTEM_SIZE 4096
#define NON_BLOCK 0xff



typedef struct {
    int fs_size;                            // 파일시스템 전체 크기(4B)
    int inode_count;                        // 최대 inode 개수(4B)
    int block_count;                        // 최대 데이터 블록 개수(4B)
    int block_size;                         // 블록 크기(바이트) (4B)
    int free_inodes;                        // 가용 inode 개수(4B)
    int free_blocks;                        // 가용 데이터 블록 개수(4B)
    char inode_alloc_bitmap[MAX_FILES];     // 사용중인 inode 관리 배열(16B)
    char block_alloc_bitmap[MAX_BLOCKS];    // 사용중인 데이터 블록 관리 배열(208B)
    char padding[8];                        // 남은 공간 패딩(8B)
} Superblock;                               // 총 256B

typedef struct {
    unsigned int size;                      // 256B
    unsigned char indirect_block;           // 1B
    unsigned char blocks[MAX_FILE_BLOCKS];  // 3B
    char file_name[MAX_FILENAME_LEN];       // 24B
} Inode;                                    // 총 32B

typedef struct {
    char data[BLOCK_SIZE];  // 16B
} DataBlock;  

typedef struct{
    Superblock superblock;          // 256B
    Inode inodes[MAX_FILES];        // 32B * 16 = 512B
    DataBlock blocks[MAX_BLOCKS];   // 16B * 208 = 3328B
} FileSystem;                       // 총 4096B



void printSB(const Superblock* sb)
{
    printf("Superblock Information:\n");
    printf("\tFilesystem Size: %d bytes\n", sb->fs_size);
    printf("\tBlock Size: %d bytes\n", sb->block_size);

    // available?
    printf("\tAvailable Inodes: %d/%d\n", sb->free_inodes, sb->inode_count);
    printf("\tAvailable Blocks: %d/%d\n", sb->free_blocks, sb->block_count);
}

void printFile(const FileSystem* fs)
{
    printf("Detailed File Information:\n");

    // loop each inode
    for(int i = 0; i < MAX_FILES; i++)
    {
        // seek for activated inode
        if(fs->superblock.inode_alloc_bitmap[i])
        {
            const Inode* in = &(fs->inodes[i]);

            printf("\tFile: %s\n", in->file_name);
            printf("\t\tSize: %u\n", in->size);
            printf("\t\tInode: %d\n", i);

            // Direct Block
            unsigned char flag = 1;
            printf("\t\tDirect blocks: ");
            for(int j = 0; j < MAX_FILE_BLOCKS; j++)
            {
                if(in->blocks[j] != NON_BLOCK)
                {
                    if(!flag)
                        printf(", ");

                    printf("%u", in->blocks[j]);
                    flag = 0;
                }
            }
            if(flag)
                printf("none");
            
            printf("\n");

            // InDirect Block ( single indirect block, single indirection )
            if(in->indirect_block != NON_BLOCK)
            {
                printf( "\t\tIndirect block: %u\n", in->indirect_block);
                printf("\t\tIndirect data blocks: ");
     
                // indirect
                unsigned char flag = 1;
                const DataBlock* indirectB = &(fs->blocks[in->indirect_block]);
                for(int j = 0; j < BLOCK_SIZE; j++)
                {
                    unsigned char blockValue = (unsigned char)indirectB->data[j];
                    if(blockValue == NON_BLOCK)
                        break;

                    if(!flag)
                        printf(", ");

                    printf("%u", blockValue);
                    flag = 0;
                }

                printf("\n");
            }
        }
    }
}

// Reassemble file payload across Direct and Single Indirect data blocks
void procDataBlock(const FileSystem* fs, const Inode* in, const unsigned char blkN, 
    const char* type, const char* start, char** pos)
{
    const DataBlock* db = &(fs->blocks[blkN]);

    int remains = in->size - (*pos - start);
    if(remains <= 0)
        return;

    int readingSize = 0;
    if(remains > BLOCK_SIZE)
        readingSize = BLOCK_SIZE;
    else
        readingSize = remains;

    printf("Block [%02d] %s: %.*s\n", blkN, type, readingSize, db->data);

    memcpy(*pos, db->data, readingSize);
    *pos += readingSize;
}

void executeRead(const FileSystem* fs, FILE* inputFile)
{
    // 1. read length, file name
    int len = 0;
    if (fread(&len, sizeof(int), 1, inputFile) != 1) return;

    char name[MAX_FILENAME_LEN];
    if (fread(name, len, 1, inputFile) != 1) return;
    name[len] = '\0';

    // 2. compare file name
    const Inode* in = NULL;
    int idx = 0;
    for (; idx < MAX_FILES; idx++)
        if (fs->superblock.inode_alloc_bitmap[idx] && strcmp(fs->inodes[idx].file_name, name) == 0)
        {
            in = &(fs->inodes[idx]);
            break;
        }
    if (!in)
        return;

    // 3. print read operation

        // file contents
    char* contents = malloc(in->size + 1);
    char* pos = contents;

        // inode 
    printf("CMD : READ %s\n", in->file_name);
    printf("Inode [%02d]: %s (file size : %u B)\n", idx, in->file_name, in->size);

        // direct block
    for(int i = 0; i < MAX_FILE_BLOCKS; i++)
        if(in->blocks[i] != NON_BLOCK)
            procDataBlock(fs, in, in->blocks[i], "Direct", contents, &pos);

        // indirect block
    if(in->indirect_block != NON_BLOCK)
    {
        const DataBlock* db = &(fs->blocks[in->indirect_block]);

            // table
        unsigned char flag = 1;
        printf("Block [%02d] Indirect Table:", in->indirect_block);
        for(int i = 0; i < BLOCK_SIZE; i++)
        {
            unsigned char val = (unsigned char)db->data[i];
            if(val == NON_BLOCK)
                break;

            if(!flag)
                printf(",");

            printf(" %u", val);
            flag = 0;
        }

        printf("\n");

            // element
        for(int i = 0; i < BLOCK_SIZE; i++)
        {
            unsigned char val = (unsigned char)db->data[i];
            if(val == NON_BLOCK)
                break;

            procDataBlock(fs, in, val, "Indirect", contents, &pos);
        }
    }

        // file contents
    contents[in->size] = '\0';
    printf("File Contents: %s\n\n", contents);

    free(contents);
}

int main(int argc, char* argv[])
{
    FileSystem* fs;
    fs = malloc(sizeof(FileSystem));
    if(!fs)
    {
        fprintf(stderr, "fs malloc error\n");
        return 1;
    }

    FILE* inputFile = openInputStream(argc, argv);
    if (fread(fs, FILESYSTEM_SIZE, 1, inputFile) != 1)
    {
        free(fs);
        return 1;
    }

    unsigned char cmd;
    while (fread(&cmd, sizeof(unsigned char), 1, inputFile) == 1)
    {
        if (cmd == 0x01)
            executeRead(fs, inputFile);
    }

    printf("Filesystem Status:\n");
    printSB(&(fs->superblock));
    printFile(fs);

    free(fs);
    if (inputFile != stdin)
        fclose(inputFile);

    return 0;
}
