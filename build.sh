#!/bin/sh

if [ ! -d "bin" ]; then
    mkdir bin
fi
gcc -g -o bin/mergesort mergesort.c
