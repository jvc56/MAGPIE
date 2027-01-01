#!/bin/zsh
# attack.sh NAME ROUNDS MASK [START.g]: trains an exploiter of data/NAME on training games, reports it on test games
cd ${0:A:h}; o=data/$1; in=${4:--}; for r in $(seq 1 $2); do for k in 1 0 3 2; do ./ex3 fit data/train $o.train.q $in $o.g $3 0 $k 60 .1 1000 0 40 > /dev/null; in=$o.g; done; ./ex3 eval data/test $o.test.q $o.g | sed -n '1,2p;5p'; done
