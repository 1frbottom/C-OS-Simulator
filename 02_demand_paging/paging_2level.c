#include <stdio.h>
#include <stdlib.h>

// 2-Level Hierarchical Demand Paging Virtual Memory Simulator
// - Allocates 1 frame for L1 Page Table at startup; allocates L2 Page Table frames on-demand upon Page Fault
// - Eliminates page table frame waste for unreferenced virtual address ranges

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
    int ptFrame_L1;         // L1 PT's start frame
    int curRefIdx;
    int faultCnt;
} Process;

typedef struct config {
    int pageSize;           // unit of dividing memory
    int pasFrameN;
    int vasPageN;
    // user variable below
    int entryN_L1;          // L1 PT's entry number
    int entryN_L2;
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

        tempP->ptFrame_L1 = 0;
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
        if((*pasIdx) + 1 > cf->pasFrameN)
        {
            printf("Out of memory!!\n");
            *isOutOfM = 1;

            break;
        }

        arrP[i]->ptFrame_L1 = *pasIdx;

        // initialize each entry of L1 PT
        unsigned char* baseAddr_L1 = pas + (arrP[i]->ptFrame_L1 * cf->pageSize);
        for(int j = 0; j < cf->entryN_L1; j++)
        {
            // address operation
            // start address in PAS + offset for L1 + offset for each PTE
            Pte* currPte = (Pte*)(baseAddr_L1 + (j * PTE_SIZE));

            currPte->vflag = PAGE_INVALID;
            currPte->refCnt = 0;
            currPte->frame = 0;
            currPte->pad = 0;
        }

        (*pasIdx)++;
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

        unsigned char* baseAddr_L1 = pas + (currP->ptFrame_L1 * cf->pageSize);

        int pageIdx = currP->references[currP->curRefIdx];
        int ptIdx_L1 = pageIdx / cf->entryN_L2;

        Pte* pte_L1 = (Pte*)(baseAddr_L1 + (ptIdx_L1 * PTE_SIZE));

        if(pte_L1->vflag == PAGE_INVALID)    // page fault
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

                pte_L1->vflag = PAGE_VALID;
                pte_L1->frame = *pasIdx;

                // initialize L2 PT
                unsigned char* baseAddr_L2 = pas + (pte_L1->frame * cf->pageSize);
                for(int i = 0; i < cf->entryN_L2; i++)
                {
                    Pte* pte_L2 = (Pte*)(baseAddr_L2 + (i * PTE_SIZE));
                    pte_L2->vflag = PAGE_INVALID;
                    pte_L2->refCnt = 0;
                    pte_L2-> frame = 0;
                    pte_L2->pad = 0;
                }

                (*pasIdx)++;
            }
        }
        else    // pte_L1->vflag == PAGE_VALID
        {
            // L1 -> hit, so directly go to refer L2
        }

        if(*(isOutOfM))
        {
            tempCnt = (tempCnt + 1) % arrpSize;
            continue;
        }

        unsigned char* baseAddr_L2 = pas + (pte_L1->frame * cf->pageSize);
        int ptIdx_L2 = pageIdx % cf->entryN_L2;

        Pte* pte_L2 = (Pte*)(baseAddr_L2 + (ptIdx_L2 * PTE_SIZE));

        if(pte_L2->vflag == PAGE_VALID)     // hit
            pte_L2->refCnt++;
        else                                // page fault
        {
            if(*pasIdx >= cf->pasFrameN)    // memory check
            {
                printf("Out of memory!!\n");
                *isOutOfM = 1;
            }
            else
            {
                currP->faultCnt++;

                pte_L2->frame = *pasIdx;
                pte_L2->vflag = PAGE_VALID;
                pte_L2->refCnt =1;

                (*pasIdx)++;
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

        Pte* pte_L1;
        unsigned char* baseAddr_L1 = pas + (tempP->ptFrame_L1 * cf->pageSize);

        // loop Layer 1
        int allocN_L2 = 0;
        int allocN_Data = 0;
        for(int j = 0; j < cf->entryN_L1; j++)
        {
            pte_L1 = (Pte*)(baseAddr_L1 + (j * PTE_SIZE));
            if(pte_L1->vflag == PAGE_VALID)
            {
                allocN_L2++;

                // loop Layer 2
                unsigned char* baseAddr_L2 = pas + (pte_L1->frame * cf->pageSize);
                for(int k = 0; k < cf->entryN_L2; k++)
                {
                    Pte* pte_L2 = (Pte*)(baseAddr_L2 + (k * PTE_SIZE));
                    if(pte_L2->vflag == PAGE_VALID)
                        allocN_Data++;
                }
            }
        }

        // !!! Allocated Frames : L1 PT frame (1) + L2 PT frames + data frames !!!
        int allocN = 1 + allocN_L2 + allocN_Data;
        printf("** Process %03d: Allocated Frames=%03d PageFaults/References=%03d/%03d\n", 
        tempP->pid, allocN, tempP->faultCnt, tempP->curRefIdx);

        // each pte's info
        for(int j = 0; j < cf->entryN_L1; j++)
        {
            pte_L1 = (Pte*)(baseAddr_L1 + (j * PTE_SIZE));
            if(pte_L1->vflag == PAGE_VALID)
            {
                printf("(L1PT) %03d -> %03d\n", j, pte_L1->frame);

                unsigned char* baseAddr_L2 = pas + (pte_L1->frame * cf->pageSize);
                for(int k = 0; k < cf->entryN_L2; k++)
                {
                    Pte* pte_L2 = (Pte*)(baseAddr_L2 + (k * PTE_SIZE));
                    if(pte_L2->vflag == PAGE_VALID)
                    {
                        // should consider former L2 entries when counting ( not use loop index like L1 )
                        printf("(L2PT) %03d -> %03d REF=%03d\n", j * cf->entryN_L2 + k, pte_L2->frame, pte_L2->refCnt);
                    }
                }
            }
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
    cf.entryN_L2 = cf.pageSize / PTE_SIZE;
    cf.entryN_L1 = cf.vasPageN / cf.entryN_L2;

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
