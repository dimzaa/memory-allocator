#include <unistd.h>
#include <cstring>
#include <cmath>
#include <iostream>
#include <sys/mman.h>

struct BlockHeader {
    size_t block_size;
    bool available;
    BlockHeader* next_block;
    BlockHeader* prev_block;
};
const size_t BLOCK_MIN_SIZE = 128;
const size_t BLOCK_MAX_SIZE = 128 * 1024;
const size_t ORDER_MAX = 10;
const size_t TOTAL_BLOCK_COUNT = 32;
const size_t TOTAL_BLOCKS = 128;
const size_t ALIGN_SIZE = TOTAL_BLOCK_COUNT * BLOCK_MAX_SIZE;
const size_t HEADER_SIZE = sizeof(BlockHeader);
size_t total_mmap_bytes = 0;
size_t total_blocks_count = 0;

class MemoryAllocator {
private:
    BlockHeader* available_blocks[ORDER_MAX + 1];
    
    MemoryAllocator() {
        for (size_t i = 0; i <= ORDER_MAX; ++i) available_blocks[i] = nullptr;
        
        void *base_ptr = get_aligned_memory(ALIGN_SIZE);
        if (base_ptr == NULL) exit(1);
            
        for (size_t i = 0; i < TOTAL_BLOCK_COUNT; ++i) {
            BlockHeader *current = reinterpret_cast<BlockHeader*>(reinterpret_cast<char*>(base_ptr) + i * BLOCK_MAX_SIZE);
            current->block_size = BLOCK_MAX_SIZE;
            current->available = true;
            current->next_block = (i == TOTAL_BLOCK_COUNT - 1) ? nullptr : reinterpret_cast<BlockHeader*>(reinterpret_cast<char*>(current) + BLOCK_MAX_SIZE);
            current->prev_block = (i == 0) ? nullptr : reinterpret_cast<BlockHeader*>(reinterpret_cast<char*>(current) - BLOCK_MAX_SIZE);
        }
        available_blocks[ORDER_MAX] = reinterpret_cast<BlockHeader*>(base_ptr);
    }

 void insert_node_sorted(BlockHeader* node, BlockHeader* current) {
    node->next_block = current->next_block;
    node->prev_block = current;
    if (current->next_block != nullptr) {
        current->next_block->prev_block = node;
    }
    current->next_block = node;
}

void add_to_free_list(BlockHeader* node, int order) {
    BlockHeader* head = available_blocks[order];
    if (head == nullptr) {
        node->next_block = nullptr;
        node->prev_block = nullptr;
        available_blocks[order] = node;
        return;
    }
    if (node < head) {
        node->prev_block = nullptr;
        node->next_block = head;
        head->prev_block = node;
        available_blocks[order] = node;
        return;
    }
    BlockHeader* current = head;
    while (current->next_block != nullptr && current->next_block < node) {
        current = current->next_block;
    }
    insert_node_sorted(node, current);
}
    void* divide_block(BlockHeader* block, size_t required_size) {
        while (block->block_size >= 2*required_size) {
            int order = (block->block_size <= BLOCK_MIN_SIZE) ? 0 : (size_t)ceil(log2(block->block_size / BLOCK_MIN_SIZE));
            block->block_size /= 2;
            BlockHeader* partner = reinterpret_cast<BlockHeader*>(reinterpret_cast<char*>(block) + block->block_size);
            total_blocks_count++;
            add_to_free_list(partner, order - 1);

            partner->block_size = block->block_size;
            partner->available = true;
        }
        block->next_block = nullptr;
        block->prev_block = nullptr;
        return block;
    }

    void* get_aligned_memory(size_t allocation_size) {
        void* new_break = sbrk (allocation_size + ALIGN_SIZE);
        if (new_break == (void*)-1) {return NULL;}
        total_blocks_count = TOTAL_BLOCK_COUNT;
        uintptr_t original_addr = reinterpret_cast<uintptr_t>(new_break);
        uintptr_t aligned_addr = (original_addr + ALIGN_SIZE - 1) & ~(ALIGN_SIZE - 1);
        sbrk(aligned_addr - original_addr);

        return reinterpret_cast<void*>(aligned_addr);
    }

  void* locate_free_block(size_t required_size) {
    int start_order = (int)log2(required_size) - (int)log2(BLOCK_MIN_SIZE);
    
    for (int level = start_order; level <= (int)ORDER_MAX; ++level) {
        BlockHeader* found = available_blocks[level];
        if (found == nullptr) continue;
        available_blocks[level] = found->next_block;
        if (found->next_block != nullptr) {
            found->next_block->prev_block = nullptr;
        }
        found->available = false;
        return divide_block(found, required_size);
    }
    return nullptr;
}

public:
    MemoryAllocator& operator=(const MemoryAllocator&) = delete;
    MemoryAllocator(const MemoryAllocator&) = delete;
    static MemoryAllocator& getInstance() {
        static MemoryAllocator instance;
        return instance;
    }
    size_t get_free_block_count() {
    size_t count = 0;
    for (size_t level = 0; level <= ORDER_MAX; ++level) {
        BlockHeader* current = available_blocks[level];
        while (current != nullptr) {
            count++;
            current = current->next_block;
        }
    }
    return count;
   }
    size_t get_free_bytes_total() {
        size_t total = 0;
        for (size_t i = 0; i <= ORDER_MAX; ++i) {
            BlockHeader* iter = available_blocks[i];
            while (iter) {
                total += iter->block_size - HEADER_SIZE;
                iter = iter->next_block;
            }
        }
        return total;
    }

    void* smalloc(size_t size)
    {
        if (size == 0 || size > 100000000) return NULL;
        size += HEADER_SIZE;
        if (size > BLOCK_MAX_SIZE) {
            void* mem = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
            if (mem == MAP_FAILED) return NULL;
            
            BlockHeader* metadata = reinterpret_cast<BlockHeader*>(mem);
            metadata->block_size = size;
            total_blocks_count++;
            total_mmap_bytes += metadata->block_size;

            return reinterpret_cast<void*>((char*)mem + HEADER_SIZE);
        }
        else {
            void *block = locate_free_block(size);
            if (!block) return NULL;
            return (void*)((char*)block + HEADER_SIZE);
        }
    }

    void* scalloc(size_t num, size_t size)
    {
        size_t total_size = num * size;
        void *ptr = smalloc(total_size);
        if (ptr != NULL) {
            std::memset(ptr, 0, total_size);
        }
        return ptr;
    }

    bool try_expand_with_buddy(BlockHeader** current_block, size_t needed_size, void* original_data) {
    size_t current_order = log2((*current_block)->block_size / BLOCK_MIN_SIZE);
    BlockHeader* buddy = (BlockHeader*)((*current_block)->block_size ^ (size_t)(*current_block));
    
    while (buddy->available && current_order < ORDER_MAX) {
        if ((*current_block)->block_size - HEADER_SIZE >= needed_size) {
            break;
        }
        if (!buddy->prev_block && !buddy->next_block) {
            available_blocks[current_order] = nullptr;
        }
        if (buddy->prev_block) {
            buddy->prev_block->next_block = buddy->next_block;
        }
        if (buddy->next_block) {
            buddy->next_block->prev_block = buddy->prev_block;
        }
        if (buddy < *current_block) {
            *current_block = buddy;
        }
        (*current_block)->block_size *= 2;
        current_order++;
        total_blocks_count--;
        buddy = (BlockHeader*)((size_t)(*current_block) ^ (*current_block)->block_size);
    }
    if ((*current_block)->block_size - HEADER_SIZE >= needed_size) {
        BlockHeader* old_header = (BlockHeader*)((char*)original_data - HEADER_SIZE);
        std::memmove((char*)(*current_block) + HEADER_SIZE, original_data, old_header->block_size);
        return true;
    }
    
    return false;
}
void* srealloc(void* oldp, size_t size) {
    if (size == 0 || size > 100000000) return NULL;
    if (!oldp) return smalloc(size);
    
    BlockHeader *old_header = (BlockHeader*)((char*)oldp - HEADER_SIZE);
    if (old_header->block_size > BLOCK_MAX_SIZE) {
        if (old_header->block_size == size) return oldp;
        sfree(oldp);
        return smalloc(size);
    }
    if (old_header->block_size - HEADER_SIZE >= size) {
        return oldp;
    }
    BlockHeader *expanded = old_header;
    if (try_expand_with_buddy(&expanded, size, oldp)) {
        return (char*)expanded + HEADER_SIZE;
    }
    void *new_ptr = smalloc(size);
    if (new_ptr) {
        std::memmove(new_ptr, oldp, old_header->block_size);
        sfree(oldp);
    }
    return new_ptr;
}

void merge_with_buddies(BlockHeader** block, size_t* order) {
    BlockHeader* buddy = (BlockHeader*)((size_t)(*block) ^ (*block)->block_size);
    while (buddy->available && *order < ORDER_MAX) {
        if (!buddy->next_block && !buddy->prev_block) {
            available_blocks[*order] = nullptr;
        }
        if (buddy->prev_block) {
            buddy->prev_block->next_block = buddy->next_block;
        }
        if (buddy->next_block) {
            buddy->next_block->prev_block = buddy->prev_block;
        }
        *block = (*block < buddy) ? *block : buddy;
        (*block)->block_size *= 2;
        (*order)++;
        total_blocks_count--;
        buddy = (BlockHeader*)((size_t)(*block) ^ (*block)->block_size);
    }
}

void sfree(void* p) {
    if (!p) return;
    BlockHeader *block = (BlockHeader*)((char*)p - HEADER_SIZE);
    if (block->available) return;
    if (block->block_size > BLOCK_MAX_SIZE) {
        total_blocks_count--;
        total_mmap_bytes -= block->block_size;
        munmap(block, block->block_size);
        return;
    }
    size_t order = (block->block_size <= BLOCK_MIN_SIZE) ? 0 :  (size_t)log2(block->block_size / BLOCK_MIN_SIZE);
    merge_with_buddies(&block, &order);
    block->available = true;
    add_to_free_list(block, order);
}
};

void *smalloc(size_t size) { return MemoryAllocator::getInstance().smalloc(size); }
void *scalloc(size_t num, size_t size) { return MemoryAllocator::getInstance().scalloc(num, size); }
void sfree(void *p) { return MemoryAllocator::getInstance().sfree(p); }
void *srealloc(void *oldp, size_t size) { return MemoryAllocator::getInstance().srealloc(oldp, size); }
size_t _num_free_blocks() { return total_blocks_count == 0 ? 0 : MemoryAllocator::getInstance().get_free_block_count(); }
size_t _num_free_bytes() { return total_blocks_count == 0 ? 0 : MemoryAllocator::getInstance().get_free_bytes_total(); }
size_t _num_meta_data_bytes() { return total_blocks_count == 0 ? 0 : (total_blocks_count * HEADER_SIZE); }
size_t _size_meta_data() { return HEADER_SIZE; }
size_t _num_allocated_blocks() { return total_blocks_count; }
size_t _num_allocated_bytes() { return total_blocks_count == 0 ? 0 : (BLOCK_MAX_SIZE * TOTAL_BLOCK_COUNT) - (total_blocks_count * HEADER_SIZE) +  total_mmap_bytes; }