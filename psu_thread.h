#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <ucontext.h>
#include <pthread.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/ucontext.h>
#include <netinet/in.h>
#include <netdb.h>

//you write the code here
struct psu_thread_info{
	ucontext_t ctx;
	void *stack_addr;
	size_t stack_size;
};
typedef struct psu_thread_info psu_thread_info_t;

struct thread_setup_args{
	psu_thread_info_t migrated_thread;
	void *migrated_stack_addr; // address of migrated stack
};

struct start_info{
	void *(*func)(void *);
	void *arg;
};

//migrate is a global flag, used to control migration behaviour in psu_thread_migrate()
int MODE, migrate;
int server_port, server_fd;
ucontext_t *migrated_return_ctx = NULL;
struct sockaddr_in serv_addr;

void error(const char *msg)
{
    perror(msg);
    exit(1);
}

static void *thread_wrapper(void *arg)
{
	struct start_info info = *(struct start_info *)arg;
	free(arg);
	void *return_addr = info.func(info.arg);

	// if migrated thread, use ctx to return back to original context and exit cleanly
	if (migrated_return_ctx != NULL)
		setcontext(migrated_return_ctx);

	return return_addr;
}

static void offset_pointers(struct thread_setup_args *arg) {
	//apply offset to pointers and registers in the stack if they point to source stack
	uintptr_t stack_base = (uintptr_t)arg->migrated_thread.stack_addr;
	uintptr_t stack_end = stack_base + arg->migrated_thread.stack_size;
	uintptr_t offset = (uintptr_t)arg->migrated_stack_addr - stack_base;

	size_t n = arg->migrated_thread.stack_size / sizeof(uint64_t);
	uint64_t *addr = (uint64_t *)arg->migrated_stack_addr;
	
	for(size_t i = 0; i < n; i++) {
		if(addr[i] >= stack_base && addr[i] <= stack_end) { // if address lies in source [stack_base, stack_end] range, add offset
			addr[i] = addr[i] + offset;
		}
	}

	size_t n_regs = sizeof(arg->migrated_thread.ctx.uc_mcontext.gregs) / sizeof(arg->migrated_thread.ctx.uc_mcontext.gregs[0]);
	for(size_t i = 0; i < n_regs; i++) {
		uintptr_t reg = arg->migrated_thread.ctx.uc_mcontext.gregs[i];
		if(reg >= stack_base && reg <= stack_end){
			arg->migrated_thread.ctx.uc_mcontext.gregs[i] = reg + offset;
		}
	}

	arg->migrated_thread.ctx.uc_mcontext.fpregs = &arg->migrated_thread.ctx.__fpregs_mem;
}

void* migration_thread_setup(void *arg){
	struct thread_setup_args *args = arg; 
	// used to allow migrated thread to return and exit cleanly, 
	//otherwise it would try to access the return addresses migrated in source stack and get seg fault
	ucontext_t thread_ctx;
	migrated_return_ctx = &thread_ctx;
	swapcontext(&thread_ctx, &args->migrated_thread.ctx);
	return NULL;
}

void psu_translate_hostname(const char *hostname, char *ip_address, size_t ip_address_len)
{
	// This is a helper function used by app5.c
	// The default behavior is a direct copy, assuming hostname is an ip address.
	// You can also modify this function if you want to either: 
    // 1) Use customized hostname nicknames: e.g. read from a text file, which mapping alias (machine1) to ip address (130.203.16.21)
    // 2) Use the default W135 hostname like e5-cse-135-02, see https://man7.org/linux/man-pages/man3/getaddrinfo.3.html

	snprintf(ip_address, ip_address_len, "%s", hostname);

	return;
}

void psu_thread_setup_init(int mode)
{
	// set up variables necessary for the execution of the program.
	server_port = 8080;
	MODE = mode;
	migrate = 0;

	// if mode > 0, create server socket and listen
	if (MODE > 0) {
		server_fd = socket(AF_INET, SOCK_STREAM, 0);
		if (server_fd < 0) 
			error("ERROR opening server socket");
		bzero((char *) &serv_addr, sizeof(serv_addr));
		serv_addr.sin_family = AF_INET;
		serv_addr.sin_addr.s_addr = INADDR_ANY;
		serv_addr.sin_port = htons(server_port);
		if (bind(server_fd, (struct sockaddr *) &serv_addr, sizeof(serv_addr)) < 0) 
			error("ERROR on binding");
		listen(server_fd,5);
	}
	return;
}

int psu_thread_create(pthread_t *tid, void * (*user_func)(void*), void *user_args)
{
	// make thread related setup
	// create thread and start running the function based on *user_func
	
	int thread_result;
	if (MODE == 0) {
		struct start_info *info = malloc(sizeof(*info));
		info->arg = user_args;
		info->func = user_func;
		thread_result = pthread_create(tid, NULL, thread_wrapper, info);
	}
	else {
		//create server socket
		struct sockaddr_in cli_addr;
		socklen_t clilen = sizeof(cli_addr);
		int client_fd = accept(server_fd, (struct sockaddr *) &cli_addr, &clilen);
		if (client_fd < 0) 
			error("ERROR on accept");
		
		// allocate memory on heap to receive thread metadata and stack data
		struct thread_setup_args *mig_thread_args = malloc(sizeof(*mig_thread_args));

		ssize_t received = recv(client_fd, &mig_thread_args->migrated_thread, sizeof(mig_thread_args->migrated_thread), 0);

		size_t stack_size = mig_thread_args->migrated_thread.stack_size;
		mig_thread_args->migrated_stack_addr = malloc(stack_size + 16384);

		ssize_t received_stack = 0;
		while(received_stack < stack_size) {
			ssize_t n = recv(client_fd, mig_thread_args->migrated_stack_addr + received_stack, 
				stack_size - received_stack, 0);
			received_stack += n;
		}
		close(client_fd);
		// calculate the offset to stack addr caused by migration as well as registers
		offset_pointers(mig_thread_args);

		migrate = 1;
		pthread_attr_t attr;
		pthread_attr_init(&attr);
		pthread_attr_setstack(&attr, mig_thread_args->migrated_stack_addr, stack_size + 16384);
		thread_result = pthread_create(tid, &attr, migration_thread_setup, mig_thread_args);
		pthread_attr_destroy(&attr);
	}
	return thread_result; 
}

void psu_thread_migrate(const char *hostname)
{
	//thread Migration related code
	psu_thread_info_t pt_info;

	getcontext(&pt_info.ctx);

	if(migrate == 0) {
		//create client socket to send thread metadata and stack data
		struct hostent *server;
		int client_fd = socket(AF_INET, SOCK_STREAM, 0);
		if (client_fd < 0)
			error("ERROR opening client socket");
		server = gethostbyname(hostname);
		if (server == NULL) {
			fprintf(stderr,"ERROR, no such host\n");
			exit(0);
		}
		bzero((char *) &serv_addr, sizeof(serv_addr));
		serv_addr.sin_family = AF_INET;
		bcopy((char *)server->h_addr, (char *)&serv_addr.sin_addr.s_addr, server->h_length);
		serv_addr.sin_port = htons(server_port);
		if (connect(client_fd, (struct sockaddr *) &serv_addr,sizeof(serv_addr)) < 0) 
			error("ERROR connecting");

		//void* return_addr = __builtin_return_address(0);
		//printf("Return address is = %p\n", return_addr);
		//pt_info.return_addr = return_addr;
		pthread_attr_t attr;
		pthread_getattr_np(pthread_self(), &attr);
		pthread_attr_getstack(&attr, &pt_info.stack_addr, &pt_info.stack_size);
		pthread_attr_destroy(&attr);

		// send thread and stack metadata
		ssize_t sent = send(client_fd,(char *)&pt_info, sizeof(pt_info), 0);
		//printf("Sent Metadata = %zd\n", sent);
		ssize_t sent_stack = 0;
		while(sent_stack < pt_info.stack_size){
			ssize_t n = send(client_fd, pt_info.stack_addr + sent_stack, pt_info.stack_size - sent_stack, 0);
			sent_stack += n;
			//printf("Sent: %zd, Remaining: %zd\n", n, pt_info.stack_size - sent_stack);
		}
		//printf("Sent Stack = %zd\n", sent_stack);
		close(client_fd);
		
		//used to handle scenarios like app4, wherein migrated thread needs to be sent to another machines
		//handles exit for migrated thread, otherwise would result in seg fault.
		if(migrated_return_ctx != NULL)
			setcontext(migrated_return_ctx);

		pthread_exit(NULL);
	}
	migrate = 0;
	return;
}
