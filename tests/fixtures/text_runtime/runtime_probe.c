#define main l001_generated_main
#include L001_GENERATED_C
#undef main

int main(void) {
#if L001_TEXT_PROBE == 1
    const unsigned char bad[] = {0xe2, 0x28, 0xa1};
    (void)l001_text_from_utf8(bad, sizeof bad, 7);
#elif L001_TEXT_PROBE == 2
    const unsigned char bad[] = {0xc0, 0x80};
    (void)l001_text_from_utf8(bad, sizeof bad, 7);
#elif L001_TEXT_PROBE == 3
    const unsigned char bad[] = {0xf0, 0x9f};
    (void)l001_text_from_utf8(bad, sizeof bad, 7);
#elif L001_TEXT_PROBE == 4
    const unsigned char bad[] = {0xed, 0xa0, 0x80};
    (void)l001_text_from_utf8(bad, sizeof bad, 7);
#elif L001_TEXT_PROBE == 5
    const unsigned char good[] = {'a', 0, 0xc3, 0xa9};
    l001_text text = l001_text_from_utf8(good, sizeof good, 7);
    if (text.length != 4 || text.owner == NULL || memcmp(text.data, good, 4)) return 5;
    l001_text cloned = l001_text_clone(&text, 7);
    if (cloned.owner != text.owner || text.owner->refs != 2) return 6;
    l001_text_release(text);
    if (cloned.owner->refs != 1) return 7;
    l001_text_release(cloned);
#elif L001_TEXT_PROBE == 6
    (void)l001_text_allocate(SIZE_MAX, 7);
#elif L001_TEXT_PROBE == 7
    const unsigned char good[] = {'x'};
    l001_text text = l001_text_from_utf8(good, sizeof good, 7);
    (void)l001_text_clone(&text, 7);
#elif L001_TEXT_PROBE == 8
    const unsigned char good[] = {'x'};
    (void)l001_text_from_utf8(good, sizeof good, 7);
#elif L001_TEXT_PROBE == 9
    const unsigned char good[] = {'x'};
    l001_text left = {good, SIZE_MAX, NULL};
    l001_text right = {good, 1, NULL};
    (void)l001_text_concat(&left, &right, 7);
#else
#error unsupported text probe
#endif
    return 0;
}
