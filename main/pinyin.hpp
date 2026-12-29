// The generator checks the sort order, syllable length and three-byte UTF-8 range.
struct PinyinEntry {
    char sound[7];
    uint8_t count;
    const char16_t *words;
    bool candidate(int i,char (&word)[4]) const {
        if(unsigned(i)>=count) return false;
        unsigned c=words[i];
        word[0]=char(0xe0 | c>>12);
        word[1]=char(0x80 | ((c>>6)&63));
        word[2]=char(0x80 | (c&63));
        word[3]=0;
        return true;
    }
};
static constexpr PinyinEntry vocabulary[]={
    #include "generated/dictionary.inc"
};
static const PinyinEntry *find_pinyin(const char *sound,bool prefix=false) {
    if(!*sound) return nullptr;
    const int size=sizeof vocabulary/sizeof vocabulary[0];
    int lo=0,hi=size;
    while(lo<hi) {
        int mid=(lo+hi)/2;
        int order=strcmp(vocabulary[mid].sound,sound);
        if(!order) return &vocabulary[mid];
        if(order<0) lo=mid+1;
        else hi=mid;
    }
    return prefix && lo<size && !strncmp(vocabulary[lo].sound,sound,strlen(sound))?&vocabulary[lo]:nullptr;
}
