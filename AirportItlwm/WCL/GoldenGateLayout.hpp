#pragma once

struct GoldenGateText {
    uintptr_t base;
    size_t size;

    bool contains(uintptr_t address, size_t length) const
    {
        return base && address >= base && length <= size && address - base <= size - length;
    }

    static uintptr_t destination(uintptr_t operand)
    {
        int32_t displacement;
        memcpy(&displacement, reinterpret_cast<const void *>(operand), sizeof(displacement));
        return operand + sizeof(displacement) + displacement;
    }

    template <size_t N, size_t R>
    bool matches(uintptr_t address, const uint8_t (&pattern)[N], const uint8_t (&relocations)[R]) const
    {
        if (!contains(address, N))
            return false;
        const auto *code = reinterpret_cast<const uint8_t *>(address);
        size_t start = 0;
        for (auto offset : relocations) {
            if (memcmp(code + start, pattern + start, offset - start))
                return false;
            start = offset + sizeof(int32_t);
        }
        return !memcmp(code + start, pattern + start, N - start);
    }

    uintptr_t mountRoutine(uintptr_t wrapper, uintptr_t compare, uintptr_t zero) const
    {
        // Only the RIP-relative LEA and CALL operands in the pinned templates vary.
        static_assert(sizeof(mountEntryBytes) == 149 && sizeof(kernelMountBytes) == 166, "mount ABI");
        constexpr uint8_t thread = 55, firstCompare = 73, secondCompare = 92, clear = 77;
        constexpr uint8_t mount = sizeof(mountEntryBytes) - sizeof(int32_t);
        constexpr uint8_t entryRefs[] = {48, thread, 65, firstCompare, 84, secondCompare, mount};
        constexpr uint8_t mountRefs[] = {53, clear};
        if (!matches(wrapper, mountEntryBytes, entryRefs) ||
            !contains(destination(wrapper + thread), 1) ||
            destination(wrapper + firstCompare) != compare || destination(wrapper + secondCompare) != compare)
            return 0;
        const auto target = destination(wrapper + mount);
        // bzero is in __HIB, outside the __TEXT section validated before reading the callee.
        return matches(target, kernelMountBytes, mountRefs) && destination(target + clear) == zero ? target : 0;
    }

    uintptr_t initOperand(uintptr_t task, uintptr_t load) const
    {
        // Bound the search by the next frame prologue and at most one page of text.
        constexpr uint8_t frame[] = {0x55, 0x48, 0x89, 0xe5};
        if (!contains(task, sizeof(frame)) || !contains(load, 1) ||
            memcmp(reinterpret_cast<const void *>(task), frame, sizeof(frame)))
            return 0;
        const auto *code = reinterpret_cast<const uint8_t *>(task);
        size_t end = sizeof(frame);
        while (end < PAGE_SIZE && contains(task + end, sizeof(frame)) &&
            memcmp(code + end, frame, sizeof(frame)))
            ++end;
        if (end == PAGE_SIZE || !contains(task + end, sizeof(frame)))
            return 0;

        // mov %rbx,%rdi; call load_init_program; movl $1,disp32(%rip)
        static_assert(sizeof(initCallBytes) == 18, "init ABI");
        constexpr uint8_t initRefs[] = {4, 10};
        uintptr_t found = 0;
        for (size_t i = sizeof(frame); i + sizeof(initCallBytes) <= end; ++i) {
            if (code[i + 3] != 0xe8 || !matches(task + i, initCallBytes, initRefs))
                continue;
            const auto operand = task + i + initRefs[0];
            if (destination(operand) != load)
                continue;
            if (found || operand % alignof(int32_t))
                return 0;
            found = operand;
        }
        return found;
    }
};
