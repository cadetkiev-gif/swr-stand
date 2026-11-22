test: test/test_core.cpp $(wildcard lib/swr_core/*.h)
	g++ -std=c++11 -Wall -Wextra -O1 -o /tmp/swr_test test/test_core.cpp && /tmp/swr_test
