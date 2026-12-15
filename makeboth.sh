#!/bin/bash

# set to the pick SDK path

echo $PICO_SDK_PATH

mkdir pico
cd pico
cmake -DPICO_BOARD=pico ..
make -j7
cd ..

mkdir pico2
cd pico2
cmake -DPICO_BOARD=pico2 ..
make -j7
cd ..

mkdir pico_acia
cd pico_acia
cmake -DAPPLE1_ENABLE_ACIA=ON -DAPPLE1_ENABLE_LED_LATCH=ON ..
make -j7
cd ..

mkdir pico2_acia
cd pico2_acia
cmake -DPICO_BOARD=pico2 -DAPPLE1_ENABLE_ACIA=ON -DAPPLE1_ENABLE_LED_LATCH=ON ..
make -j7
cd ..
