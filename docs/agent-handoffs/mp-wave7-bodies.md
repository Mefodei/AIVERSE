# Place dynamic body presentation

cc867ef16c6b29d1a6f7f2350464ba49cbfa815f — apps/place/PlacePredict.cpp, PlacePredict.h, PlaceClient.cpp, PlaceClient.h and PlaceView.cpp. The client can display simulated dynamic proxies inside place.bodyPredictionRadius with a one-metre transition, a 50 ms correction half-life and a three-metre snap. Reused object IDs retire old proxies. No pose feeds back into the authoritative simulation. GPU-TWIN: exempt — local display smoothing and selection over the existing prediction world.

Staged whitespace and local path checks passed. No standalone build. Integrate with PlaceConfig::bodyPredictionRadius from the server branch and run the dynamic push tests, client build and Studio checks on the combined tree.
