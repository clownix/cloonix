#!/bin/bash
# clean_net.sh [net] - what a run left of a net: the net stopped if it still
# runs, its helper processes killed, its mounts taken off deepest first, then
# its directory removed. Nothing is removed while a mount stays: it is told
# with what holds it, exit 1.
NET=${1:-nemo}
DIR=/var/lib/cloonix/${NET}
echo "cleaning ${DIR}"

why_alive() {
  local pid=$1 st
  st=$(ps -o stat= -p ${pid} 2>/dev/null | tr -d " ")
  case "${st}" in
    "")   echo "gone" ;;
    Z*)   echo "state ${st} (zombie: already exited, waiting on its parent \
$(ps -o ppid= -p ${pid} 2>/dev/null | tr -d ' '))" ;;
    D*)   echo "state ${st} (uninterruptible, stuck in the kernel: a mount \
or an i/o that never returns. kill cannot touch it)" ;;
    *)    echo "state ${st}" ;;
  esac
}

running=$(pgrep -f "cloonix-main-server.* ${NET}$" 2>/dev/null | head -1)
if [ -n "${running}" ]; then
  echo "  the net is still running (cloonix-main-server pid ${running})"
  echo "  asking it to stop"
  cloonix stop ${NET} >/dev/null 2>&1
  for w in $(seq 1 40); do
    pgrep -f "cloonix-main-server.* ${NET}$" >/dev/null 2>&1 || break
    sleep 1
  done
  if pgrep -f "cloonix-main-server.* ${NET}$" >/dev/null 2>&1; then
    echo "  it did not stop. Killing the servers by hand:"
    for pat in cloonix-main-server cloonix-gui-server cloonix-doorways \
               cloonix-proxymous cloonix-lan cloonix-suid-power; do
      for pid in $(pgrep -f "${pat}.*[ /_]${NET}([ /]|$)" 2>/dev/null); do
        echo -n "    ${pat} pid ${pid}"
        err=$(sudo kill -9 ${pid} 2>&1)
        if [ -n "${err}" ]; then
          echo " -- kill said: ${err}"
        else
          echo
        fi
      done
    done
    sleep 2
  fi

  still=$(pgrep -f "cloonix-main-server.* ${NET}$" 2>/dev/null)
  if [ -n "${still}" ]; then
    echo "  THE NET IS STILL UP. cloonix-main-server survived kill -9:"
    for pid in ${still}; do
      echo "    pid ${pid}: $(why_alive ${pid})"
      echo "      cmdline: $(tr "\0" " " < /proc/${pid}/cmdline 2>/dev/null)"
      echo "      wchan  : $(cat /proc/${pid}/wchan 2>/dev/null)"
    done
    echo
    echo "  Nothing below this point can work while it runs: it holds the"
    echo "  mounts of ${DIR} in its own namespace, so rm -rf fails and a"
    echo "  new net cannot have the same name. Stopping here rather than"
    echo "  cleaning around it."
    exit 1
  fi
  echo "  the net is down, carrying on with the cleanup"
fi

for c in /sys/fs/cgroup/cloonix_${NET}/*/; do
  [ -e ${c}cgroup.kill ] || continue
  echo "  killing container $(basename ${c})"
  echo 1 | sudo tee ${c}cgroup.kill > /dev/null
done
for n in $(ls /run/netns 2>/dev/null | grep -E "^cloonix_${NET}(_|$)"); do
  echo "  deleting netns ${n}"
  sudo ip netns del ${n} >/dev/null 2>&1
done

# the helpers of its items, left by a server that died
for pid in $(pgrep -f "cloonix-(nat|a2b|sat|lte|bt-air|c2c|snf|lan|kvm) .*[ /]${NET}([ /]|$)" 2>/dev/null); do
  echo "  killing leaked pid ${pid}: $(tr "\0" " " < /proc/${pid}/cmdline 2>/dev/null | cut -c1-100)"
  sudo kill -9 ${pid} 2>/dev/null
done

# Deepest first: .../tmpfs/upper has to be unmounted before .../tmpfs, and a
# reverse sort of the paths puts them in that order.
n=0
for m in $(mount | awk '{print $3}' | grep "^${DIR}/" | sort -r); do
  if sudo umount "${m}" 2>/dev/null || sudo umount -l "${m}" 2>/dev/null; then
    n=$((n+1))
  else
    echo "  COULD NOT UNMOUNT ${m}"
  fi
done
echo "  unmounted ${n}"

# "mount" shows THIS namespace only.
elsewhere=$(sudo awk -v d="${DIR}" \
            '$5 == d || index($5, d "/") == 1 { print $5 }' \
            /proc/*/mountinfo 2>/dev/null | sort -u)
left=$(mount | awk '{print $3}' | grep -c "^${DIR}/")
if [ "${left}" -ne 0 ] || [ -n "${elsewhere}" ]; then
  echo "  still mounted, not removing anything. What holds them:"
  for m in $(mount | awk '{print $3}' | grep "^${DIR}/"; echo "${elsewhere}"); do
    [ -z "${m}" ] && continue
    echo "    ${m}"
    sudo fuser -vm "${m}" 2>&1 | sed "s/^/      /"
  done
  echo
  echo "  A mount this script cannot see in its own namespace belongs to a"
  echo "  process that still has one: a container, or a server that survived."
  exit 1
fi
if sudo rm -rf ${DIR}; then
  echo "  ${DIR} removed"
else
  echo "  COULD NOT REMOVE ${DIR}. What is left, and what holds it:"
  sudo ls -la ${DIR} 2>&1 | head -n 20 | sed "s/^/    /"
  sudo fuser -vm ${DIR} 2>&1 | sed "s/^/    /"
  exit 1
fi
