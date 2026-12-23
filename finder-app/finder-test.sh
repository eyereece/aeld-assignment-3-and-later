#!/bin/sh
# Tester script for assignment 1 and assignment 2
# Author: Siddhant Jajoo

set -e
set -u

SCRIPT_DIR=$(CDPATH= cd "$(dirname "$0")" && pwd)
PATH="$SCRIPT_DIR:$PATH"

CONF_DIR=/etc/finder-app/conf

if [ ! -d "$CONF_DIR" ]; then
    CONF_DIR="$SCRIPT_DIR/conf"
fi

NUMFILES=10
WRITESTR=AELD_IS_FUN
WRITEDIR=/tmp/aeld-data

username=$(cat "$CONF_DIR/username.txt")

if [ $# -lt 3 ]; then
    echo "Using default value ${WRITESTR} for string to write"

    if [ $# -lt 1 ]; then
        echo "Using default value ${NUMFILES} for number of files to write"
    else
        NUMFILES=$1
    fi
else
    NUMFILES=$1
    WRITESTR=$2
    WRITEDIR=/tmp/aeld-data/$3
fi

MATCHSTR="The number of files are ${NUMFILES} and the number of matching lines are ${NUMFILES}"

echo "Writing ${NUMFILES} files containing string ${WRITESTR} to ${WRITEDIR}"

rm -rf "$WRITEDIR"

assignment=$(cat "$CONF_DIR/assignment.txt")

if [ "$assignment" != "assignment1" ]; then
    mkdir -p "$WRITEDIR"

    if [ -d "$WRITEDIR" ]; then
        echo "$WRITEDIR created"
    else
        exit 1
    fi
fi

for i in $(seq 1 "$NUMFILES"); do
    writer "$WRITEDIR/${username}$i.txt" "$WRITESTR"
done

OUTPUTSTRING=$(finder.sh "$WRITEDIR" "$WRITESTR")

printf '%s\n' "$OUTPUTSTRING" > /tmp/assignment4-result.txt

rm -rf /tmp/aeld-data

if printf '%s\n' "$OUTPUTSTRING" | grep "$MATCHSTR"; then
    echo "success"
    exit 0
else
    echo "failed: expected ${MATCHSTR} in ${OUTPUTSTRING} but instead found"
    exit 1
fi
