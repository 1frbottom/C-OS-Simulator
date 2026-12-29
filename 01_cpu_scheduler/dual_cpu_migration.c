#include "list.h"

// -------------------------------------------------------------

// Dual-CPU Process Scheduler Simulator (2): Load Balancing & Idle-Core Process Migration

#define IDLE_PID 100
#define IDLE_OPCODE 0xff
#define CONTEXT_SWITCH_TIME 10
#define MIGRATION_TIME 30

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
    struct list_head job, wait, ready;
} Process;

typedef struct cpu {
	int id;
	Process* p;
	int readyQ_size;	// except for idleP
	int cs_time;		// remaining context switch time
	int mig_time;		// remaining migration time
	int prev_pid, next_pid;
	int idle_clocks;
	struct list_head wait, ready;
} CPU;

// struct done.

// -------------------------------------------------------------

// forward declaration
void addProcessToReadyQ(CPU* cpu, Process* currP, const int clock);

void setIdleProcess(CPU* cpu, Process* p, const int clock)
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
	INIT_LIST_HEAD(&(p->job));
	INIT_LIST_HEAD(&(p->wait));
	INIT_LIST_HEAD(&(p->ready));

	addProcessToReadyQ(cpu, p, clock);
}

void migrationCheck(CPU* cpu, const int clock)
{
	if(cpu->mig_time > 0)
	{
		cpu->mig_time--;


		if(cpu->mig_time == 0) // explicitly
		{
			Process *currP, *nextP;
			list_for_each_entry_safe(currP, nextP, &(cpu->wait), wait)
			{
				list_add_tail(&(currP->ready), &(cpu->ready));
				list_del(&(currP->wait));
				cpu->readyQ_size++;

				printf("%04d  CPU%d: Migrate : COMPLETED!\tPID: %03d\n", clock, cpu->id, currP->pid);
			}
		}
	}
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
			if(cpu1->p == NULL && cpu2->p == NULL)
			{
				addProcessToReadyQ(cpu1, currP, clock);
				list_del_init(&(currP->job));
			}
			else if(cpu1->p->pid == IDLE_PID)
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

	// set idle proecess ( for each readyQ )
	Process* idleP_1 = malloc(sizeof(Process));
	setIdleProcess(cpu1, idleP_1, clock);
	Process* idleP_2 = malloc(sizeof(Process));
	setIdleProcess(cpu2, idleP_2, clock);
}

void seekProcess(CPU* cpu, const int clock)
{
	Process* tempP = NULL;

	if(cpu->readyQ_size > 0)
	{
		Process *currP, *nextP;
		list_for_each_entry_safe(currP, nextP, &(cpu->ready), ready)
		{
            if(currP->pid != IDLE_PID)
			{
                tempP = currP;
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
		cpu->readyQ_size--;

		if(clock > 0)
			cpu->cs_time = CONTEXT_SWITCH_TIME;

		list_del(&(tempP->ready));
	}
	else	// only idleP left
	{	
		// tempP == idleP
		tempP = list_entry(cpu->ready.next, Process, ready);

		if(cpu->p == NULL)
		{
			cpu->next_pid = tempP->pid;
			cpu->p = tempP;

			if(clock > 0)
			{
				cpu->cs_time = CONTEXT_SWITCH_TIME;
			}
		}
		else if(cpu->p->pid != IDLE_PID)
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

		// operation is done right now
		if(ongoingP->remaining_time <= 0)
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
		}
		else	// nah, hop up to next op
		{	
			Code tempC = ongoingP->ops[ongoingP->pc];	// pc already increased

			if(ongoingP->pid != IDLE_PID)
				ongoingP->remaining_time = tempC.len;
		}
	}
}

void migrate(CPU* idleCpu, CPU* busyCpu, const int clock)
{
	// NULL or Idle
	if(idleCpu->p == NULL || idleCpu->p->pid == IDLE_PID)
	{
		if(list_empty(&(idleCpu->wait)) && busyCpu->readyQ_size > 0)
		{
			int migN = busyCpu->readyQ_size / 2;

			if(migN > 0)
			{
				// migrate
				int cnt = 0;
				Process *currP, *nextP;
				list_for_each_entry_safe_reverse(currP, nextP, &(busyCpu->ready), ready)
				{
					if(currP->pid != IDLE_PID)
					{
						busyCpu->readyQ_size--;
						list_del_init(&(currP->ready));

						currP->cpuId = idleCpu->id;
						list_add_tail(&(currP->wait), &(idleCpu->wait));

						cnt++;
						if(cnt >= migN)
							break;
					}
				}

				idleCpu->mig_time = MIGRATION_TIME;
			}
		}
	}

	// check
	migrationCheck(idleCpu, clock);
}

void processCPU(CPU* cpu, const int clock, int* termN) 
{
    if(cpu->cs_time > 0)  // on cs
	{
        cpu->idle_clocks++;
	}
    else	// not on cs
	{    
        // if cpu do nothing (idling : pretend to be executed here)
        if(cpu->p == NULL || cpu->p->pid == IDLE_PID)	
		{    
            cpu->idle_clocks++;

			if(cpu->readyQ_size > 0)
            	seekProcess(cpu, clock);
        }
		else
		{
			executeProcess(cpu, clock, termN);		// execute only user's process

			if(clock == 0 )	// very first, no cs_time 
				cpu->cs_time = 0;
		}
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

		INIT_LIST_HEAD(&(currP->job));
		INIT_LIST_HEAD(&(currP->wait));
		INIT_LIST_HEAD(&(currP->ready));

		// put single process into job_Q
		list_add_tail(&(currP->job), &job_Q);
		jobQ_size++;
	}

	CPU cpu1 = { .id = 1 };
	INIT_LIST_HEAD(&(cpu1.wait));
	INIT_LIST_HEAD(&(cpu1.ready));

	CPU cpu2 = { .id = 2 };
	INIT_LIST_HEAD(&(cpu2.wait));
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
		if (clock <= 0)		// it only called once started (2-3)
		{
			loadBalance(&cpu1, &cpu2, &job_Q, clock);

			// initial execute
			processCPU(&cpu1, clock, &termN);
			processCPU(&cpu2, clock, &termN);
		}

		// 2.5 migration ( check for migration need, start migration )
		migrate(&cpu1, &cpu2, clock);
		migrate(&cpu2, &cpu1, clock);
		
		// 3. cpu logic
		processCPU(&cpu1, clock, &termN);
		processCPU(&cpu2, clock, &termN);

		if(processN <= termN)
			break;

		// while done ----------------------------------------------------------------
		clock++;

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
	list_for_each_entry_safe_reverse(currP, nextP, &cpu1.wait, wait)
	{
		free(currP->ops);
		free(currP);
	}
	list_for_each_entry_safe_reverse(currP, nextP, &cpu2.wait, wait)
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
