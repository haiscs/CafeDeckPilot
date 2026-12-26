#pragma once
#define CDP_VERSION "1.2.0"
constexpr int CDP_PORT = 4810;

// Collects random numbers for the encryption. To be called when an application starts, before serverStart
void serverSeed();
void serverStart();
void serverStop();
// The application is about to close: the server stops answering, without waiting for its thread
void serverRequestStop();
// The application is closing: finish as soon as possible
bool serverStopping();
