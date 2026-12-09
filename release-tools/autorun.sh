#!/system/bin/busybox sh

mkdir -p bin
chmod 0750 /bin

if [ -x /system/sbin/NwInquire ]; then
    /system/sbin/NwInquire &
fi

busybox echo 0 > /proc/sys/net/netfilter/nf_conntrack_checksum

mkdir -p /root /run
mount -t tmpfs -o mode=0700,size=8m,nodev,nosuid tmpfs /run
/system/custom/bootstrap.sh &

/etc/huawei_process_start
