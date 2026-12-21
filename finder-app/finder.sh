#!/bin/sh

if [ "$#" -lt 2 ]; then
    echo "Error: filesdir and searchstr needed"
    exit 1
fi

filesdir="$1"
searchstr="$2"

# make sure filesdir is valid dir
if [ ! -d "$filesdir" ]; then
    echo "Error: $filesdir is not a dir"
    exit 1
fi

# count every file recursively
numfiles=$(find "$filesdir" -type f -print | wc -l)

# couunt lines containing searchstr
numlines=$(grep -rFah -- "$searchstr" "$filesdir" | wc -l)

echo "The number of files are $numfiles and the number of matching lines are $numlines"
