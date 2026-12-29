#include "list.h"

// -------------------------------------------------------------

// Dual-CPU Process Scheduler Simulator (1): Load Balancing & I/O Awaiting

#define IDLE_PID 100
#define IDLE_OPCODE 0xff
#define CONTEXT_SWITCH_TIME 10

typedef struct code {
	unsigned char op;
    unsigned char len;
} Code;

typedef struct process {
    int pid;
    int arrv_time;
    int code_bytes;
    Code *ops;	// array
	int cpuId;
	int pc;
	int remaining_time;
    struct list_head job, ready;	// not ptr
} Process;

typedef struct cpu {
	int id;
	Process* p;
	int readyQ_size;	// except for idleP
	int cs_time;		// remaining context switch time
	int prev_pid, next_pid;
	int idle_clocks;
	int isIdleIn;
	int needSeekP;		// for call seekProcess once on a clock
	struct list_head ready;
} CPU;

// struct done.

// -------------------------------------------------------------

void setIdleProcess(Process* p, struct list_head* job)
{
	p->pid = IDLE_PID;
	p->arrv_time = 0;
	p->code_bytes = 2;
	p->ops = malloc(p->code_bytes);
	if(p->ops == NULL)
	{
		fprintf(stderr, "failed to allocate ops in function setIdleProcess.\n");

		return;
	}

	p->ops[0].op = IDLE_OPCODE;
	p->ops[0].len = 0;
	p->pc = 0;
	p->remaining_time = 0;
	list_add_tail(&(p->job), job);
}

void contextSwitchCheck(CPU* cpu, const int clock)
{
	if(cpu->cs_time > 0)
	{
		cpu->cs_time--;

		if(cpu->cs_time <= 0)
			printf("%04d CPU%d: Switched\tfrom: %03d\tto: %03d\n", 
		clock, cpu->id, cpu->prev_pid, cpu->next_pid);
	}
}

void addProcessToReadyQ(CPU* cpu, Process* currP, const int clock)
{
	list_add_tail(&(currP->ready), &(cpu->ready));
	
	if(currP->pid != IDLE_PID)
		cpu->readyQ_size++;

	currP->cpuId = cpu->id;

	printf("%04d CPU%d: Loaded PID: %03d\tArrival: %03d\tCodesize: %03d\n", clock, cpu->id, currP->pid, currP->arrv_time, currP->code_bytes);
}

void loadBalance(CPU* cpu1, CPU* cpu2, struct list_head* job_Q, const int clock)
{
	Process *currP, *nextP;

	list_for_each_entry_safe(currP, nextP, job_Q, job)
	{
		// on time, but not allocated
		if((currP->arrv_time <= clock))
		{
			// initial idle 처리
			if(currP->pid == IDLE_PID && cpu1->isIdleIn == 0)
			{
				addProcessToReadyQ(cpu1, currP, clock);
				list_del_init(&(currP->job));
				cpu1->isIdleIn = 1;

				continue;
			}
			else if(currP->pid == IDLE_PID && cpu2->isIdleIn == 0)
			{
				addProcessToReadyQ(cpu2, currP, clock);
				list_del_init(&(currP->job));
				cpu2->isIdleIn = 1;

				continue;
			}

			// load balancing
			if(cpu1->readyQ_size < cpu2->readyQ_size)
			{
				addProcessToReadyQ(cpu1, currP, clock);
				list_del_init(&(currP->job));
			}
			else if(cpu1->readyQ_size > cpu2->readyQ_size)
			{
				addProcessToReadyQ(cpu2, currP, clock);
				list_del_init(&(currP->job));
			}
			else	// if equals
			{	
				if(clock == 0 || cpu1->p->pid == IDLE_PID)	// curcuit rule
				{	
					addProcessToReadyQ(cpu1, currP, clock);
					list_del_init(&(currP->job));
				}
				else if(cpu2->p->pid == IDLE_PID)
				{
					addProcessToReadyQ(cpu2, currP, clock);
					list_del_init(&(currP->job));
				}
				else	// none of them not idling
				{	
					addProcessToReadyQ(cpu1, currP, clock);
					list_del_init(&(currP->job));
				}
			}
		}
	}
}

void seekProcess(CPU* cpu, const int tempClock)
{
	Process* tempP = NULL;

	if(cpu->readyQ_size > 0)
	{
		struct list_head *pos;
        list_for_each(pos, &(cpu->ready))
		{ 
            Process *currentP = list_entry(pos, Process, ready);
            if(currentP->pid != IDLE_PID)
			{
                tempP = currentP;

                break;
            }
        }
	}

	if(tempP != NULL)
	{
		if(cpu->p != NULL)
			cpu->prev_pid = cpu->p->pid;

		// allocate
		cpu->next_pid = tempP->pid;	
		cpu->p = tempP;
		cpu->cs_time = CONTEXT_SWITCH_TIME;
		cpu->readyQ_size--;

		list_del(&(tempP->ready));
	}
	else	// idleP
	{	
		// tempP == idleP
		tempP = list_entry(cpu->ready.next, Process, ready);

		if(cpu->p == NULL)
		{
			cpu->next_pid = tempP->pid;
			cpu->p = tempP;

			if(tempClock > 0)
			{
				cpu->cs_time = CONTEXT_SWITCH_TIME;
			}
		}
		else if(cpu->p != NULL && cpu->p->pid != IDLE_PID)
		{
			cpu->prev_pid = cpu->p->pid;

			// allocate
			cpu->next_pid = tempP->pid;
			cpu->p = tempP;
			cpu->cs_time = CONTEXT_SWITCH_TIME;

		}
	}
}

void executeProcess(CPU* cpu, const int clock, int* termN)
{
	Process* ongoingP = cpu->p;

	// single operation(tuple) not done
	if(ongoingP->remaining_time > 0)
	{	
		// decrease time, pc adjust
		ongoingP->remaining_time--;

		if(ongoingP->pid == IDLE_PID)
			cpu->idle_clocks++;
		else if(ongoingP->ops[ongoingP->pc].op == 0x01)
			cpu->idle_clocks++;
			
		// operation is done right now
		if(ongoingP->remaining_time <= 0 && ongoingP->pid != IDLE_PID)
			ongoingP->pc++;
	}

	if(ongoingP->remaining_time <= 0)	// operation done
	{	
		// whole single process done?
		if(ongoingP->pc * (int)sizeof(Code) >= ongoingP->code_bytes)
		{
			// terminate process
			(*termN)++;
			cpu->prev_pid = ongoingP->pid;

			// deallocate
			free(ongoingP->ops);
			free(ongoingP);
			cpu->p = NULL;

			seekProcess(cpu, clock);
			cpu->needSeekP = 1;
		}
		else	// nah, hop up to next op
		{	
			Code tempC = ongoingP->ops[ongoingP->pc];	// pc already increased

			if(ongoingP->pid != IDLE_PID)
				ongoingP->remaining_time = tempC.len;

			if(tempC.op == 0x01)
				printf("%04d CPU%d: OP_IO START len: %03d ends at: %04d\n", 
			clock, cpu->id, tempC.len, clock + tempC.len);
		}
	}
}

void processCPU(CPU* cpu, const int clock, int* termN) 
{
    if(cpu->cs_time > 0)  // on cs
        cpu->idle_clocks++;
    else	// not on cs
	{    
        // ongoing process on cpu?
		// no (1. very first of simulation, 2. very after process done)
        if(cpu->p == NULL || cpu->p->pid == IDLE_PID)	
		{    
            cpu->idle_clocks++;

            if(cpu->needSeekP != 1)
                seekProcess(cpu, clock);	// it only starts context switch
        }

		if(clock == 0 && cpu->p != NULL)	// very first, no cs_time 
			cpu->cs_time = 0;

        if(cpu->cs_time <= 0 && cpu->p != NULL)
			executeProcess(cpu, clock, termN);
            
    }
}

int main(int argc, char* argv[])
{
	FILE *inputFile = stdin;

	if(argc == 2)
	{
        inputFile = fopen(argv[1], "rb");
        if(inputFile == NULL)
		{
			fprintf(stderr, "ERROR : fopen failed\n");
            return 1;
        }
    }

	// -----------------------------------------------------------------------

	// make dummy head instance (not ptr)
	LIST_HEAD(job_Q);

	Process *currP, *nextP;
	int jobQ_size = 0;

	// read for first 3 members
	while(1)
	{
		currP = malloc(sizeof(Process));
		if(!currP)
			break;

		if(fread(&(currP->pid), sizeof(currP->pid), 1, inputFile) != 1)
		{
			free(currP);
			break;
		}

		fread(&(currP->arrv_time), sizeof(currP->arrv_time), 1, inputFile);
		fread(&(currP->code_bytes), sizeof(currP->code_bytes), 1, inputFile);

		currP->remaining_time = 0;
		currP->pc = 0;

		// dynamic array -> read
		currP->ops = malloc(currP->code_bytes);
		if(!currP->ops)
		{
			fprintf(stderr, "FAILED : memory allocation");
			free(currP);

			continue;
		}

		for(int i = 0; i < currP->code_bytes / (int)sizeof(Code); i++)
			if((fread(&currP->ops[i], sizeof(Code), 1, inputFile)) != 1)
			{
				fprintf(stderr, "FAILED : fread");
				free(currP->ops);
				free(currP);

				continue;
			}

		// put single process into job_Q
		list_add_tail(&(currP->job), &job_Q);
		jobQ_size++;
	}

	// set idle proecess ( for each jobQ )
	Process* idleP_1 = malloc(sizeof(Process));
	setIdleProcess(idleP_1, &job_Q);
	Process* idleP_2 = malloc(sizeof(Process));
	setIdleProcess(idleP_2, &job_Q);

	CPU cpu1 = { .id = 1 };
	INIT_LIST_HEAD(&(cpu1.ready));
	CPU cpu2 = { .id = 2 };
	INIT_LIST_HEAD(&(cpu2.ready));

	int clock = 0;
	int termN = 0;	// ++ every time process terminated
	const int processN = jobQ_size;
	while(processN > termN)
	{
		// 1. context switch ( decrease cnt, only happen when ongoing process is done )
		contextSwitchCheck(&cpu1, clock);
		contextSwitchCheck(&cpu2, clock);

		// 2. jobQ의 arrvTime이 된 프로세스가 각 cpu의 readyQ로 ( load balance )
		if (cpu1.cs_time <= 0 || cpu2.cs_time <= 0)
			loadBalance(&cpu1, &cpu2, &job_Q, clock);
			
		// 3. cpu logic
		processCPU(&cpu1, clock, &termN);
		processCPU(&cpu2, clock, &termN);

		if(processN <= termN)
			break;

		// while done ----------------------------------------------------------------
		clock++;

		cpu1.needSeekP = 0;
		cpu2.needSeekP = 0;
	}

	// util
	double util_cpu1 = 0.0;
	double util_cpu2 = 0.0;
	double util_total = 0.0;

	if(clock > 0)
	{
		util_cpu1 = ((double)clock - (double)cpu1.idle_clocks) / (double)clock * 100.0;
		util_cpu2 = ((double)clock - (double)cpu2.idle_clocks) / (double)clock * 100.0;
		util_total = (util_cpu1 + util_cpu2) / 2.0;
	}

	// final print
	printf("*** TOTAL CLOCKS: %04d CPU1 IDLE: %04d CPU2 IDLE: %04d CPU1 UTIL: %2.2f%% CPU2 UTIL: %2.2f%% TOTAL UTIL: %2.2f%%\n", 
	clock, cpu1.idle_clocks, cpu2.idle_clocks, util_cpu1, util_cpu2, util_total);

	// deallocate
	list_for_each_entry_safe_reverse(currP, nextP, &job_Q, job)
	{
		free(currP->ops);
		free(currP);
	}

	list_for_each_entry_safe_reverse(currP, nextP, &cpu1.ready, ready)
	{
		free(currP->ops);
		free(currP);
	}
	list_for_each_entry_safe_reverse(currP, nextP, &cpu2.ready, ready)
	{
		free(currP->ops);
		free(currP);
	}

	if (inputFile != stdin)
		fclose(inputFile);

	return 0;
}
