<<<<<<< HEAD
//*********************
// Purpose:
// Ver.:
// V1.0 : 1st release
/*********************/
#include "RM69C00.h"
#include "i2c.h"
#include "main.h"
extern I2C_HandleTypeDef hi2c3;
char I2C_RandomWrite_1_Byte(uint8_t addr,uint8_t cmd,uint8_t data,uint8_t len);
char I2C_RandomWrite_2_Byte(uint8_t addr,uint8_t cmd,uint8_t data,uint8_t data2,uint8_t len);
char I2C_RandomWrite_1_Byte(uint8_t addr,uint8_t cmd,uint8_t data,uint8_t len)
{
	uint8_t pdata[2]={0};
	pdata[0]=data;
	 if(HAL_I2C_Mem_Write(&hi2c3, addr,cmd,I2C_MEMADD_SIZE_8BIT,pdata, len, 1000)!=HAL_OK)
	 {
		  if (HAL_I2C_GetError(&hi2c3) == HAL_I2C_ERROR_AF)
		 {
			  return 1;
		 }
	 }
	 return 0;
}
char I2C_RandomWrite_2_Byte(uint8_t addr,uint8_t cmd,uint8_t data ,uint8_t data2,uint8_t len)
{
	uint8_t pdata[2]={0};
	pdata[0]=data;
	pdata[1]=data2;
	 if(HAL_I2C_Mem_Write(&hi2c3, addr,cmd,I2C_MEMADD_SIZE_8BIT,pdata, len, 1000)!=HAL_OK)
	 {
		  if (HAL_I2C_GetError(&hi2c3) == HAL_I2C_ERROR_AF)
		 {
			  return 1;
		 }
	 }
	 return 0;
}
//IC RESET
//120

///IC WRITE
void RM6DC00_Initial_Code(Mode m)
{
	uint16_t index = 0, addr_count = 0;
	const uint8_t *Init_ptr;
	switch(m)
	{
	 case PBI:
		 Init_ptr = &PBI_Initial_Table[index][0];
		 break;
	 case FD:
		 Init_ptr = &User_Code[index][0];
		 break;
	}

	while(*(Init_ptr + addr_count) != 0xFF)
	{
		if(*(Init_ptr + addr_count )<=1)
		{
			if(I2C_RandomWrite_1_Byte(0x80,*(Init_ptr + addr_count+1),*(Init_ptr + addr_count + 2),1)!=0)
			{
				for(int i=0;i<5;i++)
				{
					if(I2C_RandomWrite_1_Byte(0x80,*(Init_ptr + addr_count+1),*(Init_ptr + addr_count + 2),1)==0)
					{
						break;
					}
				}
			}
		}else if(*(Init_ptr + addr_count )==2)
		{
			if(I2C_RandomWrite_2_Byte(0x80,*(Init_ptr + addr_count+1),*(Init_ptr + addr_count + 2),*(Init_ptr + addr_count + 3),1)!=0)
			{
				for(int i=0;i<5;i++)
				{
					if(I2C_RandomWrite_2_Byte(0x80,*(Init_ptr + addr_count+1),*(Init_ptr + addr_count + 2),*(Init_ptr + addr_count + 3),1)==0)
					{
						break;
					}
				}
			}
		}
		addr_count += CMDDATA_LENGTH_MAX + 1; // each line has 6 bytes
		HAL_Delay(20);
		}
}
=======
//*********************
// Purpose:
// Ver.:
// V1.0 : 1st release
/*********************/
#include "RM69C00.h"
#include "i2c.h"
#include "main.h"
extern I2C_HandleTypeDef hi2c3;
char I2C_RandomWrite_1_Byte(uint8_t addr,uint8_t cmd,uint8_t data,uint8_t len);
char I2C_RandomWrite_2_Byte(uint8_t addr,uint8_t cmd,uint8_t data,uint8_t data2,uint8_t len);
char I2C_RandomWrite_1_Byte(uint8_t addr,uint8_t cmd,uint8_t data,uint8_t len)
{
	uint8_t pdata[2]={0};
	pdata[0]=data;
	 if(HAL_I2C_Mem_Write(&hi2c3, addr,cmd,I2C_MEMADD_SIZE_8BIT,pdata, len, 1000)!=HAL_OK)
	 {
		  if (HAL_I2C_GetError(&hi2c3) == HAL_I2C_ERROR_AF)
		 {
			  return 1;
		 }
	 }
	 return 0;
}
char I2C_RandomWrite_2_Byte(uint8_t addr,uint8_t cmd,uint8_t data ,uint8_t data2,uint8_t len)
{
	uint8_t pdata[2]={0};
	pdata[0]=data;
	pdata[1]=data2;
	 if(HAL_I2C_Mem_Write(&hi2c3, addr,cmd,I2C_MEMADD_SIZE_8BIT,pdata, len, 1000)!=HAL_OK)
	 {
		  if (HAL_I2C_GetError(&hi2c3) == HAL_I2C_ERROR_AF)
		 {
			  return 1;
		 }
	 }
	 return 0;
}
//IC RESET
//120

///IC WRITE
void RM6DC00_Initial_Code(Mode m)
{
	uint16_t index = 0, addr_count = 0;
	const uint8_t *Init_ptr;
	switch(m)
	{
	 case PBI:
		 Init_ptr = &PBI_Initial_Table[index][0];
		 break;
	 case FD:
		 Init_ptr = &User_Code[index][0];
		 break;
	}

	while(*(Init_ptr + addr_count) != 0xFF)
	{
		if(*(Init_ptr + addr_count )<=1)
		{
			if(I2C_RandomWrite_1_Byte(0x80,*(Init_ptr + addr_count+1),*(Init_ptr + addr_count + 2),1)!=0)
			{
				for(int i=0;i<5;i++)
				{
					if(I2C_RandomWrite_1_Byte(0x80,*(Init_ptr + addr_count+1),*(Init_ptr + addr_count + 2),1)==0)
					{
						break;
					}
				}
			}
		}else if(*(Init_ptr + addr_count )==2)
		{
			if(I2C_RandomWrite_2_Byte(0x80,*(Init_ptr + addr_count+1),*(Init_ptr + addr_count + 2),*(Init_ptr + addr_count + 3),1)!=0)
			{
				for(int i=0;i<5;i++)
				{
					if(I2C_RandomWrite_2_Byte(0x80,*(Init_ptr + addr_count+1),*(Init_ptr + addr_count + 2),*(Init_ptr + addr_count + 3),1)==0)
					{
						break;
					}
				}
			}
		}
		addr_count += CMDDATA_LENGTH_MAX + 1; // each line has 6 bytes
		HAL_Delay(20);
		}
}
>>>>>>> USA
