
#include "linux/jiffies.h"
#include "linux/mm_types.h"
#define LINUX

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/proc_fs.h>
#include "linux/gfp.h"
#include <linux/slab.h>
#include <linux/list.h>
#include "linux/mutex.h"
#include "linux/printk.h"
#include "linux/types.h"
#include <linux/vmalloc.h>
#include <linux/page-flags.h>
#include <linux/sched.h>
#include <linux/mm.h>
#include <linux/workqueue.h>
#include <linux/fs.h>
#include <linux/cdev.h>
#include "mp3_given.h"

MODULE_AUTHOR("Zenghao Li: zenghao2@illinois.edu");
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("CS-423 MP3");

#define DEBUG 1
#define SHARED_MEM_SIZE 128*4096
#define MAX_SAMPLE 12000

struct list_head pcb_list;
static DEFINE_MUTEX(pcb_list_lock); // mutex lock to protect pcb_list
static DEFINE_MUTEX(shared_mem_lock); // mutex lock to protect shared memory buffer




/* -------------------------------------- shared memory buffer -------------------------------- */
char* shared_mem_buffer = NULL;

// WARNING: These functions are not thread-safe. You need to make sure worker thread has been synced, or use mutex to protect these functions.

int _init_shared_mem_buffer(void){
   size_t i;
   shared_mem_buffer = vmalloc(SHARED_MEM_SIZE);
   if(!shared_mem_buffer){
      pr_err("vmalloc failed\n");
      return -ENOMEM;
   }

   for(i = 0; i < SHARED_MEM_SIZE; i+=PAGE_SIZE){
      vmalloc_to_page(shared_mem_buffer + i)->flags |= (1 << PG_reserved);
   }

   memset(shared_mem_buffer, -1, SHARED_MEM_SIZE);
   return 0;
}

int _free_shared_mem_buffer(void){
   size_t i;
   if(shared_mem_buffer){
      // Clear PG_reserved flag, so that vfree() can free the pages
      for(i = 0; i < SHARED_MEM_SIZE; i+=PAGE_SIZE){
         vmalloc_to_page(shared_mem_buffer + i)->flags &= ~(1 << PG_reserved);
      }

      vfree(shared_mem_buffer);
      shared_mem_buffer = NULL;
   }
   return 0;
}

/* ------------------------------------ PDB list -------------------------------------------*/
struct mp3_task_struct{
   pid_t pid;

   struct list_head list;
};

struct mp3_task_struct* _find_mytask_by_pid(pid_t pid){
   struct mp3_task_struct *pcb;
   list_for_each_entry(pcb, &pcb_list, list){
      if(pcb->pid == pid){
         return pcb;
      }
   }
   return NULL;
}


/* ---------------------------------------Smapling Worker Thread----------------------------------------*/
unsigned int buffer_index = 0; // the next index in share_memory_buffer that sampler should write to

#pragma pack(push, 1)   // should not be necessary in this case
struct sample_struct{
   unsigned long jiffies;
   unsigned long min_flt;
   unsigned long maj_flt;
   unsigned long cpu_time;
};
#pragma pack(pop)

void mp3_sampler_handler(struct work_struct *work){
   struct mp3_task_struct *pcb;
   struct sample_struct sample;
   unsigned long min_flt, maj_flt, utime, stime;

   // Important: should init sample struct to 0, as allocation on stack doesn't guarantee zero-initialization
   memset(&sample, 0, sizeof(struct sample_struct));

   sample.jiffies = jiffies;

   mutex_lock(&pcb_list_lock);
   list_for_each_entry(pcb, &pcb_list, list){
      if(get_cpu_use(pcb->pid, &min_flt, &maj_flt, &utime, &stime) == 0){
         sample.min_flt += min_flt;
         sample.maj_flt += maj_flt;
         sample.cpu_time += utime + stime;
      }
   }
   mutex_unlock(&pcb_list_lock);

   if(buffer_index < MAX_SAMPLE){
      memcpy(shared_mem_buffer + buffer_index*sizeof(struct sample_struct), &sample, sizeof(struct sample_struct));
      buffer_index++;
   }
   else{
      pr_info("Buffer filled, stop sampling\n");
      return;
   }

   // Schedule the next sampling when there is registered task(s)
   mutex_lock(&pcb_list_lock);
   if(!list_empty(&pcb_list)){
      // Note that the timing will drift here, as there will be scheduling and processing delays.
      // We rely on the user plotting program to correct this.
      schedule_delayed_work(container_of(work, struct delayed_work, work), msecs_to_jiffies(50));
   }
   mutex_unlock(&pcb_list_lock);

   return;
}

DECLARE_DELAYED_WORK(mp3_sampler, mp3_sampler_handler);

/* ------------------------------------------proc file entey----------------------------------------*/

struct proc_dir_entry *mp3;
struct proc_dir_entry *status;

int register_task(pid_t pid){
   struct mp3_task_struct *pcb;
   struct mp3_task_struct *tmp;
   
   mutex_lock(&pcb_list_lock);
   tmp = _find_mytask_by_pid(pid);
   mutex_unlock(&pcb_list_lock);

   if(tmp){
      pr_alert("Task already registered, Pid: %d\n", pid);
      return -EFAULT;
   }

   pcb = kmalloc(sizeof(struct mp3_task_struct), GFP_KERNEL);
   if(!pcb){
      pr_err("kmalloc failed\n");
      return -ENOMEM;
   }

   pcb->pid = pid;

   mutex_lock(&pcb_list_lock);
   // start the sampler when first task register itself
   if(list_empty(&pcb_list)){
      // TODO: might want to change the delay here
      buffer_index = 0;    // TODO: not very elegant, ring buffer will be better. But this is enough for this MP
      pr_info("Starting sampler\n");
      schedule_delayed_work(&mp3_sampler, msecs_to_jiffies(0));
   }
   list_add(&pcb->list, &pcb_list);
   mutex_unlock(&pcb_list_lock);

   return 0;
}

int deregister_task(pid_t pid){
   struct mp3_task_struct *pcb;

   mutex_lock(&pcb_list_lock);
   pcb = _find_mytask_by_pid(pid);
   if(!pcb){
      pr_alert("Task not found, Pid: %d\n", pid);
      mutex_unlock(&pcb_list_lock);
      return -EFAULT;
   }

   list_del(&pcb->list);
   kfree(pcb);

   if(list_empty(&pcb_list)){
      // Here we do nothing as cancelling sampler schedule is mananged within sampler itself.
   }
   mutex_unlock(&pcb_list_lock);

   return 0;  
}

static ssize_t mp3_read(struct file *file, char __user *buf, size_t count, loff_t *ppos)
{
   struct mp3_task_struct *pcb;
   char* k_buffer;
   int total_len = 0;
   int bytes_to_copy = 0;

   k_buffer = kmalloc(1024, GFP_KERNEL);
   if(!k_buffer){
      pr_err("kmalloc failed\n");
      return -ENOMEM;
   }

   mutex_lock(&pcb_list_lock);
   list_for_each_entry(pcb, &pcb_list, list){
      total_len += sprintf(k_buffer + total_len, "%d\n", pcb->pid);
   }
   mutex_unlock(&pcb_list_lock);

   if(total_len <= *ppos){
      kfree(k_buffer);
      return 0;
   }

   bytes_to_copy = min(count, (size_t)(total_len - *ppos));
   if(copy_to_user(buf, k_buffer + *ppos, bytes_to_copy)){
      pr_err("copy_to_user failed\n");
      kfree(k_buffer);
      return -EFAULT;
   }

   *ppos += bytes_to_copy;
   kfree(k_buffer);
   
   return bytes_to_copy;
}

static ssize_t mp3_write(struct file *file, const char __user *buf, size_t count, loff_t *ppos)
{
   pid_t pid;
   char k_buffer[256];

   int copy_size = count;
   if(copy_size > sizeof(k_buffer)){
      pr_alert("input size exceeds k_buffer(256)\n");
      copy_size = sizeof(k_buffer);
   }


   if(copy_from_user(k_buffer, buf, copy_size)){
      pr_err("copy_from_user failed\n");
      return -EFAULT;
   }

   switch (k_buffer[0]){
      case 'R':
         sscanf(k_buffer, "R %d", &pid);
         pr_info("Registering process with pid: %d\n", pid);

         if(register_task(pid)){
            pr_err("Failed to register task with pid: %d\n", pid);
         };
         break;
      case 'U':
         sscanf(k_buffer, "U %d", &pid);
         pr_info("Unregistering process with pid: %d\n", pid);

         if(deregister_task(pid)){
            pr_err("Failed to deregister task with pid: %d\n", pid);
         }

         break;
      default:
         pr_err("Unknown command, %c\n", k_buffer[0]);
         return -EFAULT;
   }
   
   return copy_size;
}

static const struct proc_ops mp3_ops = {
   .proc_read = mp3_read,
   .proc_write = mp3_write,
};


/* ------------------------------------- character device(for mmap only) ----------------------- */
// The character device exit only for user space to mmap the shared memory buffer.
struct cdev my_cdev;

// Open and release that does nothing.
int mp3_open(struct inode *inode, struct file *file){
   return 0;
}

int mp3_release(struct inode *inode, struct file *file){
   return 0;
}

/* The mmap region requested by user space is represented as a vma 
 * we can get everything we need from vma, including the start and end address of the region, and the page protection flags.
 */
int mp3_mmap(struct file* filp, struct vm_area_struct* vma){
   unsigned long pfn;
   unsigned long size;
   int offset;

   size = vma->vm_end - vma->vm_start; 
   if(size > SHARED_MEM_SIZE){
      pr_err("Requested mmpa size exceed memory buffer size\n");
      return -EINVAL;
   }

   for(offset = 0; offset < size; offset += PAGE_SIZE){
      pfn = vmalloc_to_pfn(shared_mem_buffer + offset);
      if(remap_pfn_range(vma, vma->vm_start + offset, pfn, PAGE_SIZE, vma->vm_page_prot)){
         pr_err("remap_pfn_range failed\n");
         return -EAGAIN;
      }
   }

   return 0;
}

const struct file_operations my_fops = {
   .owner = THIS_MODULE,
   .mmap = mp3_mmap,
   .open = mp3_open,
   .release = mp3_release,
};

// ------------------------------------ module init and exit -------------------------------------


// mp1_init - Called when module is loaded
int __init mp3_init(void)
{
   #ifdef DEBUG
   printk(KERN_ALERT "MP3 MODULE LOADING\n");
   #endif
   // Insert your code here ...
   _init_shared_mem_buffer();

   /* Register the identifiers of device(s)
    * Major number: the first 12 bits of the device number, used to identify the driver associated with the device.(or the type of device)
    * Minor number: the last 20 bits of the device number, used to identify a specific device (or sub-device) that the driver controls.
    * MKDEV(major, minor) simply do bit ops to combine major and minor number into a single 32-bit integer
    */
   if(register_chrdev_region(MKDEV(423, 0), 1, "node") < 0){
      pr_err("register_chrdev_region failed\n");
      return -EFAULT;
   }
   cdev_init(&my_cdev, &my_fops);
   // This registers the device with cdev_map, which is some kind of hash table that maps device numbers to cdev structures. 
   cdev_add(&my_cdev, MKDEV(423, 0), 1);   
   INIT_LIST_HEAD(&pcb_list);

   mp3 = proc_mkdir("mp3", NULL);
   status = proc_create("status", 0666, mp3, &mp3_ops);
   
   printk(KERN_ALERT "MP3 MODULE LOADED\n");

   pr_info("/*-----------------------------------CPU HZ--------------------------------------------*/\n");
   pr_info("MP3 HZ=%d\n", HZ);
   return 0;   
}

// mp1_exit - Called when module is unloaded
void __exit mp3_exit(void)
{
   struct mp3_task_struct *pcb, *tmp;

   #ifdef DEBUG
   printk(KERN_ALERT "MP3 MODULE UNLOADING\n");
   #endif
   // Insert your code here ...
   
   remove_proc_entry("status", mp3);
   remove_proc_entry("mp3", NULL);

   cancel_delayed_work_sync(&mp3_sampler);

   mutex_lock(&pcb_list_lock);
   list_for_each_entry_safe(pcb, tmp, &pcb_list, list){
      list_del(&pcb->list);
      kfree(pcb);
   }
   mutex_unlock(&pcb_list_lock);

   cdev_del(&my_cdev);
   unregister_chrdev_region(MKDEV(423, 0), 1);

   _free_shared_mem_buffer();
   

   printk(KERN_ALERT "MP3 MODULE UNLOADED\n");
}

// Register init and exit funtions
module_init(mp3_init);
module_exit(mp3_exit);
