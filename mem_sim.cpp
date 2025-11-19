#include "mem_sim.h"

sim_database* init_system(char exe_file_name[], char swap_file_name[], int text_size, int data_size, int bss_heap_stack_size) {
    if (exe_file_name == NULL || swap_file_name == NULL) {
        fprintf(stderr, "File names cannot be NULL\n");
        return NULL;
    }

    sim_database* sim_db = (sim_database*)malloc(sizeof(sim_database));
    if (sim_db == NULL) {
        perror("Failed to allocate memory for sim_database");
        return NULL;
    }

    // Initialize main memory to zero
    memset(sim_db->main_memory, '0', MEMORY_SIZE);

    // Open the executable file
    sim_db->program_fd = open(exe_file_name, O_RDONLY);
    if (sim_db->program_fd == -1) {
        fprintf(stderr, "Failed to open executable file '%s': %s\n", exe_file_name, strerror(errno));
        free(sim_db);
        return NULL;
    }

    // Open or create the swap file
    sim_db->swapfile_fd = open(swap_file_name, O_RDWR | O_CREAT, S_IRUSR | S_IWUSR);
    if (sim_db->swapfile_fd == -1) {
        fprintf(stderr, "Failed to open or create swap file '%s': %s\n", swap_file_name, strerror(errno));
        close(sim_db->program_fd);
        free(sim_db);
        return NULL;
    }

    // Initialize swap file to zero if it was created or if its size is not as expected
    off_t swap_file_size = lseek(sim_db->swapfile_fd, 0, SEEK_END);
    if (swap_file_size != SWAP_SIZE) {
        if (ftruncate(sim_db->swapfile_fd, SWAP_SIZE) == -1) {
            fprintf(stderr, "Failed to initialize swap file: %s\n", strerror(errno));
            close(sim_db->program_fd);
            close(sim_db->swapfile_fd);
            free(sim_db);
            return NULL;
        }
    }
    char *zero_buffer = (char *)malloc(SWAP_SIZE);
    if (zero_buffer == NULL) {
        perror("Failed to allocate memory for zero buffer");
        close(sim_db->program_fd);
        close(sim_db->swapfile_fd);
        free(sim_db);
        return NULL;
    }

    memset(zero_buffer, '0', SWAP_SIZE);
    lseek(sim_db->swapfile_fd, 0, SEEK_SET);
    if (write(sim_db->swapfile_fd, zero_buffer, SWAP_SIZE) != SWAP_SIZE) {
        fprintf(stderr, "Failed to write zeros to swap file: %s\n", strerror(errno));
        free(zero_buffer);
        close(sim_db->program_fd);
        close(sim_db->swapfile_fd);
        free(sim_db);
        return NULL;
    }
    free(zero_buffer);

    // Initialize page table
    for (int i = 0; i < NUM_OF_PAGES; i++) {
        sim_db->page_table[i].V = 0;
        sim_db->page_table[i].D = 0;
        sim_db->page_table[i].frame_swap = -1;
        if (i < text_size / PAGE_SIZE) {
            sim_db->page_table[i].P = 1;
        } else {
            sim_db->page_table[i].P = 0;
        }
    }

    sim_db->text_size = text_size;
    sim_db->data_size = data_size;
    sim_db->bss_heap_stack_size = bss_heap_stack_size;
    sim_db->next_free_frame = 0;

    printf("System initialized:\n");
    printf("Text size: %d, Data size: %d, BSS/Heap/Stack size: %d\n", text_size, data_size, bss_heap_stack_size);
    printf("Page table initialized:\n");
    for (int i = 0; i < NUM_OF_PAGES; i++) {
        printf("Page %d: V=%d, D=%d, P=%d, Frame/Swap=%d\n", i, sim_db->page_table[i].V, sim_db->page_table[i].D, sim_db->page_table[i].P, sim_db->page_table[i].frame_swap);
    }

    return sim_db;
}

char load(struct sim_database* mem_sim, int address) {
    int page_number = address / PAGE_SIZE;
    int offset = address % PAGE_SIZE;

    if (page_number >= NUM_OF_PAGES || page_number < 0) {
        fprintf(stderr, "Error: Address out of bounds\n");
        return 0;
    }

    page_descriptor* page = &mem_sim->page_table[page_number];

    if (page->V == 0) {  // אם הדף לא נמצא בזיכרון הראשי
        if (mem_sim->main_memory[mem_sim->next_free_frame * PAGE_SIZE] != '0') {
            int old_page_number = -1;
            for (int i = 0; i < NUM_OF_PAGES; i++) {
                if (mem_sim->page_table[i].V == 1 && mem_sim->page_table[i].frame_swap == mem_sim->next_free_frame) {
                    old_page_number = i;
                    break;
                }
            }
            if (old_page_number != -1) {
                mem_sim->page_table[old_page_number].V = 0;
                if (mem_sim->page_table[old_page_number].D == 1) {  // רק אם הדף השתנה, נשמור אותו לקובץ swap
                    if (lseek(mem_sim->swapfile_fd, old_page_number * PAGE_SIZE, SEEK_SET) == -1) {
                        perror("Error seeking in swap file");
                        return 0;
                    }
                    if (write(mem_sim->swapfile_fd, &mem_sim->main_memory[mem_sim->next_free_frame * PAGE_SIZE], PAGE_SIZE) != PAGE_SIZE) {
                        perror("Error writing to swap file");
                        return 0;
                    }
                }
            }
        }

        if (page->P == 1) {  // אם הדף הוא דף טקסט
            if (lseek(mem_sim->program_fd, page_number * PAGE_SIZE, SEEK_SET) == -1) {
                perror("Error seeking in executable file");
                return 0;
            }
            if (read(mem_sim->program_fd, &mem_sim->main_memory[mem_sim->next_free_frame * PAGE_SIZE], PAGE_SIZE) != PAGE_SIZE) {
                perror("Error reading from executable file");
                return 0;
            }
            page->frame_swap = mem_sim->next_free_frame;
        } else {  // אם הדף הוא דף נתונים או זיכרון אחר
            if (page->D == 1) {  // אם הדף הוא בדיסק סוואפ
                if (lseek(mem_sim->swapfile_fd, page_number * PAGE_SIZE, SEEK_SET) == -1) {
                    perror("Error seeking in swap file");
                    return 0;
                }
                if (read(mem_sim->swapfile_fd, &mem_sim->main_memory[mem_sim->next_free_frame * PAGE_SIZE], PAGE_SIZE) != PAGE_SIZE) {
                    perror("Error reading from swap file");
                    return 0;
                }
            } else {  // אתחול דף חדש
                memset(&mem_sim->main_memory[mem_sim->next_free_frame * PAGE_SIZE], '0', PAGE_SIZE);
            }
            page->frame_swap = mem_sim->next_free_frame;
        }
        page->V = 1;
        mem_sim->next_free_frame = (mem_sim->next_free_frame + 1) % (MEMORY_SIZE / PAGE_SIZE);
    }

    int physical_address = page->frame_swap * PAGE_SIZE + offset;
    return mem_sim->main_memory[physical_address];
}

void store(struct sim_database* mem_sim, int address, char value) {
    int page_number = address / PAGE_SIZE;
    int offset = address % PAGE_SIZE;

    if (page_number >= NUM_OF_PAGES || page_number < 0) {
        fprintf(stderr, "Error: Address out of bounds\n");
        return;
    }

    page_descriptor* page = &mem_sim->page_table[page_number];

    if (page->P == 1) {  // אם הדף הוא דף טקסט (קריאה בלבד)
        fprintf(stderr, "Error: Attempt to write in read-only page at address %d (page %d)\n", address, page_number);
        return;
    }

    if (page->V == 0) {  // אם הדף לא נמצא בזיכרון הראשי
        if (mem_sim->main_memory[mem_sim->next_free_frame * PAGE_SIZE] != '0') {
            int old_page_number = -1;
            for (int i = 0; i < NUM_OF_PAGES; i++) {
                if (mem_sim->page_table[i].V == 1 && mem_sim->page_table[i].frame_swap == mem_sim->next_free_frame) {
                    old_page_number = i;
                    break;
                }
            }
            if (old_page_number != -1) {
                mem_sim->page_table[old_page_number].V = 0;
                if (mem_sim->page_table[old_page_number].D == 1) {  // רק אם הדף השתנה, נשמור אותו לקובץ swap
                    if (lseek(mem_sim->swapfile_fd, old_page_number * PAGE_SIZE, SEEK_SET) == -1) {
                        perror("Error seeking in swap file");
                    }
                    if (write(mem_sim->swapfile_fd, &mem_sim->main_memory[mem_sim->next_free_frame * PAGE_SIZE], PAGE_SIZE) != PAGE_SIZE) {
                        perror("Error writing to swap file");
                    }
                }
            }
        }

        if (page->D == 1) {  // אם הדף הוא בדיסק סוואפ
            if (lseek(mem_sim->swapfile_fd, page_number * PAGE_SIZE, SEEK_SET) == -1) {
                perror("Error seeking in swap file");
            }
            if (read(mem_sim->swapfile_fd, &mem_sim->main_memory[mem_sim->next_free_frame * PAGE_SIZE], PAGE_SIZE) != PAGE_SIZE) {
                perror("Error reading from swap file");
            }
        } else {  // אתחול דף חדש
            memset(&mem_sim->main_memory[mem_sim->next_free_frame * PAGE_SIZE], '0', PAGE_SIZE);
        }
        page->frame_swap = mem_sim->next_free_frame;
        page->V = 1;
        mem_sim->next_free_frame = (mem_sim->next_free_frame + 1) % (MEMORY_SIZE / PAGE_SIZE);
    }

    int physical_address = page->frame_swap * PAGE_SIZE + offset;
    mem_sim->main_memory[physical_address] = value;
    page->D = 1;  // הדף שונה ולכן יש לסמן אותו כ-dirty
}

void clear_system(struct sim_database *mem_sim) {
    if (mem_sim->program_fd != -1) {
        close(mem_sim->program_fd);
    }
    if (mem_sim->swapfile_fd != -1) {
        close(mem_sim->swapfile_fd);
    }

    free(mem_sim);
}

void print_memory(sim_database* mem_sim) {
    int i;
    printf("\n Physical memory\n");
    for(i = 0; i < MEMORY_SIZE; i++) {
        printf("[%c]\n", mem_sim->main_memory[i]);
    }
}

void print_swap(sim_database* mem_sim) {
    char str[PAGE_SIZE];
    int i;
    printf("\n Swap memory\n");
    lseek(mem_sim->swapfile_fd, 0, SEEK_SET); // go to the start of the file
    while(read(mem_sim->swapfile_fd, str, PAGE_SIZE) == PAGE_SIZE) {
        for(i = 0; i < PAGE_SIZE; i++) {
            printf("[%c]\t", str[i]);
        }
        printf("\n");
    }
}

void print_page_table(sim_database* mem_sim) {
    int i;
    printf("\n page table \n");
    printf("Valid\t Dirty\t Permission \t Frame_swap\n");
    for(i = 0; i < NUM_OF_PAGES; i++) {
        printf("[%d]\t[%d]\t[%d]\t[%d]\n", mem_sim->page_table[i].V,
               mem_sim->page_table[i].D,
               mem_sim->page_table[i].P, mem_sim->page_table[i].frame_swap);
    }
}

int main() {
    struct sim_database *mem_sim; // הגדרת המשתנה mem_sim
    char val;

    mem_sim = init_system("exec_file", "swap_file", 40, 40, 120);

    val = load(mem_sim, 44);
    val = load(mem_sim, 46);
    val = load(mem_sim, 2);
    store(mem_sim, 50, 'X');
    val = load(mem_sim, 16);
    store(mem_sim, 70, 'A');
    store(mem_sim, 55, 'Y');
    store(mem_sim, 15, 'Z');
    val = load(mem_sim, 23);

    print_memory(mem_sim);
    print_swap(mem_sim);

    clear_system(mem_sim);
    return 0;
}
