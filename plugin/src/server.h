#pragma once
#define CDP_VERSION "1.0.0"
constexpr int CDP_PORT = 4810;

void serverStart();
void serverStop();
// The application is about to close: the server stops answering, without waiting for its thread
void serverRequestStop();
// The application is closing: finish as soon as possible
bool serverStopping();
