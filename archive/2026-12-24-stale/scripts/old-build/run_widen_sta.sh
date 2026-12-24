#!/bin/bash
cd /mnt/d/Data/GPCP || exit 1
export PATH=/mnt/d/Data/GPCP/GPCP/third_party/eda/bin:$PATH
unset LD_LIBRARY_PATH
make -C GPCP/syn sta DESIGN=cgra_top PDK_NAME=nangate45 CLK_FREQ_MHZ=500 \
  OUT=/mnt/d/Data/GPCP/build/syn/cgra_top-500MHz-widen \
  > /mnt/d/Data/GPCP/build/syn/widen_sta.log 2>&1
echo "EXIT=$?" >> /mnt/d/Data/GPCP/build/syn/widen_sta.log