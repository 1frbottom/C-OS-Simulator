#include <stdio.h>
#include <stdlib.h>

// 1-Level Demand Paging Virtual Memory Simulator
// - Page tables and user data frames coexist inside a raw physical memory byte array (PAS)
// - Pre-allocates fixed contiguous frames for each process's flat 1-level page table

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

#define PAGE_INVALID (0)
#define PAGE_VALID (1)
#define PTE_SIZE (4)



// Page Table Entry (total 4 Bytes, always)
typedef struct pte {
    unsigned char frame;        // allocated frame
    unsigned char vflag;        // valid-invalid bit
    unsigned char refCnt;       // reference bit
    unsigned char pad;          // padding
} Pte;

typedef struct process {
    int pid;
    int refSize;
    unsigned char* references;
    // user variable below
    int pageTableFrame;
    int curRefIdx;
    int faultCnt;
} Process;

typedef struct config {
    int pageSize;           // unit of dividing memory
    int pasFrameN;
    int vasPageN;
    // user variable below
    int ptFrameN;
} Config;


int LoadProcess(Process* arrP[], FILE* inputFile)
{
    int cnt = 0;

    Process* tempP = malloc(sizeof(Process));
    while ((fread(tempP, 8, 1, inputFile) == 1) && (cnt < 10))
    {
        tempP->references = malloc(tempP->refSize * sizeof(unsigned char));

        if (fread(tempP->references, tempP->refSize, 1, inputFile) != 1)
        {
            fprintf(stderr, "LoadProcess : tempP->references fread error");

            free(tempP->references);
            free(tempP);

            return -1;
        }

        tempP->pageTableFrame = 0;
        tempP->curRefIdx = 0;
        tempP->faultCnt = 0;
        arrP[cnt++] = tempP;

        tempP = malloc(sizeof(Process));    // for next loop
    }

    free(tempP);

    return cnt;
}

void SetupProcPageTable(Process* const arrP[], const int arrpSize, unsigned char* const pas, 
    const Config* const cf, int* pasIdx, int* isOutOfM)
{
    for(int i = 0; i < arrpSize; i++)
    {
        // memory exception
        if((*pasIdx) + cf->ptFrameN > cf->pasFrameN)
        {
            printf("Out of memory!!\n");
            *isOutOfM = 1;

            break;
        }

        arrP[i]->pageTableFrame = *pasIdx;

        // loop page table entry
        // every Pte stacks after PAS's start address
        for(int j = 0; j < cf->vasPageN; j++)
        {
            // address operation
            // start address in PAS + offset in current process + offset for each PTE
            Pte* currPte = (Pte*)(pas + 
                (arrP[i]->pageTableFrame * cf->pageSize) + (j * PTE_SIZE));

            currPte->vflag = PAGE_INVALID;
            currPte->refCnt = 0;
            currPte->frame = 0;
            currPte->pad = 0;
        }

        (*pasIdx) += cf->ptFrameN;
    }
}

void DemandPage(Process* const arrP[], const int arrpSize, unsigned char* const pas, 
    const Config* const cf, int* pasIdx, int* isOutOfM)
{

    int processN = arrpSize;
    int tempCnt = 0;
    while(!(*isOutOfM) && (processN > 0))     
    { 
        Process* currP = arrP[tempCnt];
        if(currP->curRefIdx >= currP->refSize)      // if the process is done
        {
            tempCnt = (tempCnt + 1) % arrpSize;
            continue; 
        }

            // pas + frame offset + vas offset
        Pte* currPte = (Pte*)(pas + (currP->pageTableFrame * cf->pageSize) + 
        (currP->references[currP->curRefIdx] * PTE_SIZE));

        if(currPte->vflag == PAGE_VALID)    // page hit
            currPte->refCnt++;
        else    // page fault exception
        {
            if(*pasIdx >= cf->pasFrameN)     // memory check
            {
                printf("Out of memory!!\n");
                *isOutOfM = 1;
            }
            else    // if the memory affordable
            {
                // !!! faultCnt should be increased AFTER memory check !!!
                currP->faultCnt++;

                currPte->frame = *pasIdx;
                (*pasIdx)++;

                currPte->vflag = PAGE_VALID;
                currPte->refCnt = 1;
            }
        }

        // if a process is done properly
        if(!(*isOutOfM))
        {
            currP->curRefIdx++;

            if(currP->curRefIdx >= currP->refSize)
                processN--;
        }

        tempCnt = (tempCnt + 1) % arrpSize;
    }
}

void PrintResult(Process* const arrP[], const int arrpSize, unsigned char* pas, 
    const Config* const cf, const int pasIdx)
{
    int totalFault = 0, totalRef = 0;
    for(int i = 0; i < arrpSize; i++)
    {
        Process* tempP = arrP[i];

        Pte* tempPte;
        unsigned char* baseAddr = pas + (tempP->pageTableFrame * cf->pageSize);

        // check for the allocated frame number
        // loop for one process's pages
        int allocN = 0;
        for(int j = 0; j < cf->vasPageN; j++)
        {
            tempPte = (Pte*)(baseAddr + (j * PTE_SIZE));
            if(tempPte->vflag == PAGE_VALID)
                allocN++;
        }

        // !!! Allocated Frames : allocated to Process + allocated for page table itself in PAS
        printf("** Process %03d: Allocated Frames=%03d PageFaults/References=%03d/%03d\n", 
            tempP->pid, allocN + cf->ptFrameN, tempP->faultCnt, tempP->curRefIdx);

        // each pte's info
        for(int j = 0; j < cf->vasPageN; j++)
        {
            tempPte = (Pte*)(baseAddr + (j * PTE_SIZE));
            if(tempPte->vflag == PAGE_VALID)
                printf("%03d -> %03d REF=%03d\n", j, tempPte->frame, tempPte->refCnt);
        }

        totalFault += tempP->faultCnt;
        totalRef += tempP->curRefIdx;
    }

        // final result
    printf("Total: Allocated Frames=%03d Page Faults/References=%03d/%03d\n", 
    pasIdx, totalFault, totalRef); 
}



int main(int argc, char* argv[])
{
    FILE* inputFile = openInputStream(argc, argv);

    // 0. Initialization
    Config cf;
    if (fread(&cf.pageSize, sizeof(int), 1, inputFile) != 1 ||
        fread(&cf.pasFrameN, sizeof(int), 1, inputFile) != 1 ||
        fread(&cf.vasPageN, sizeof(int), 1, inputFile) != 1)
        return 1;
   
    int pasSize = cf.pageSize * cf.pasFrameN;

        // whole frame number for one table(one process)
    cf.ptFrameN = (cf.vasPageN * PTE_SIZE) / cf.pageSize;

    // 1. Process Load
    Process* arrP[10] = { 0, };
    int arrpSize = LoadProcess(arrP, inputFile);
    if (arrpSize < 0) return 1;


    // 2. Allocate Page Table into Process
    unsigned char* pas = malloc(pasSize);
    int pasIdx = 0;     // frame, no page replacement : always increases
    int isOutOfM = 0;   // no page replacement : if the flag on then, its permanent

    SetupProcPageTable(arrP, arrpSize, pas, &cf, &pasIdx, &isOutOfM);


    // 3. Paging
    DemandPage(arrP, arrpSize, pas, &cf, &pasIdx, &isOutOfM);


    // 4. Print out Result
    PrintResult(arrP, arrpSize, pas, &cf, pasIdx);

    
    // 5. Deallocation
    for(int i = 0; i < arrpSize; i++)
    {
        free(arrP[i]->references);
        free(arrP[i]);
    }

    free(pas);

    if (inputFile != stdin)
        fclose(inputFile);

    return 0;
}
