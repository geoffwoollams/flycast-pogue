/* names.txt (scripts/names.py), the letters of the console's system software, and arena_sh4.c, in the program */
    .section .rodata
    .global flycast_pogue_names, flycast_pogue_names_end, flycast_pogue_letters, flycast_pogue_letters_end
    .global flycast_pogue_arena, flycast_pogue_arena_end
flycast_pogue_names:
    .incbin "names.txt"
flycast_pogue_names_end:
    .byte 0
flycast_pogue_letters:
    .incbin "biosfont.bin"
flycast_pogue_letters_end:
    .byte 0
    .balign 4
flycast_pogue_arena:
    .incbin "arena.bin"
flycast_pogue_arena_end:
    .byte 0
    .section .note.GNU-stack,"",@progbits
