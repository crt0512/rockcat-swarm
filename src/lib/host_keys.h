// keys the pc has to do the work for: the keyboard only says which one went down and types nothing (the macro keys of the Valo)
#pragma once

#include "internal.h"

#include <atomic>
#include <functional>
#include <memory>

struct host_key_event {
    enum { NONE, PROFILE, LAYER, KEY, STOP } what = NONE; // STOP = the key that stops a macro
    int value = 0;                                        // from 0
};

// what a family has to bring for that (family_ops::host_keys)
struct host_key_ops {
    bool (*decode)(const uint8_t *in, int n, host_key_event *ev);
    // where the keyboard is right now, asks the keyboard. layers = one per profile
    int (*where)(rockcat_device *dev, int *profile, std::vector<int> *layers);
    // the same out of the notes whoever switched it from the pc left, the keyboard doesnt say a word about that. false = no notes
    // last = what the note said the last time, it only counts when its a new one
    bool (*noted)(const device_desc *desc, std::string *last, int *profile, std::vector<int> *layers);
    // the assignments and macros of a profile without talking to the keyboard
    rockcat_profile *(*load)(const device_desc *desc, int index);
};

// types and nothing else, on a thread of its own: a macro can take minutes and the keyboard has to be listened to meanwhile
class typist {
public:
    // code = linux input code
    using sink = std::function<void(int code, bool down)>;

    typist();
    ~typist();
    // ROCKCAT_ERR_ACCESS when /dev/uinput isnt ours
    int open();
    // id = the key it came from. pressing one that repeats forever again stops it
    void play(int id, const rockcat_macro &m);
    // one press of a key that has no HID usage (volume, player)
    void tap(int id, int code);
    void stop();

    // the tests listen here, nothing is typed for real then
    static sink listen;

private:
    struct inside;
    std::unique_ptr<inside> in;
};

// the whole job, returns once stop is set
void run_host_keys(const std::string &path, const std::atomic<bool> &stop, const std::function<void(const rockcat_engine_status &)> &say);
